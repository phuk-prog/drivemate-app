package com.drivemate.app.routing

import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.voice.Priority
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * One drive: feeds GPS estimates to the navigator, speaks its prompts, and chimes once when over the limit.
 *
 * A new route takes time to find, and the screen must not wait for it: positions come in on the drive's own thread ([estimate]), and so
 * does whatever else may plan ([off]). Only one at a time uses the engine (the lock). What the maps, the settings and the logs are to be
 * told is kept until that is done and then told on the main thread, in order. The rest of the app reads [ui], [routePoints] and [place],
 * which never wait.
 */
class DriveController(
    private val navigation: Navigation,
    private val voice: Voice,
    val destinationName: String,
    /** Called with the route's points (lat, lon, ...) and what is on it, at the start and after every new route. */
    private val onRoute: (points: DoubleArray, markers: DoubleArray, lanes: ByteArray) -> Unit = { _, _, _ -> },
    private val toLat: Double = 0.0,
    private val toLon: Double = 0.0,
    private val plannedSeconds: Double = 0.0,
    /** Live traffic on the route picked in the preview. */
    initialTraffic: com.drivemate.app.online.TrafficResult? = null,
    /** The driver's pace when the drive began. */
    private val pace: Double = 1.0,
    /** At the end of a drive that kept to its route: its real time over ours at pace 1. */
    private val onLearned: (Double) -> Unit = {},
    /** At the end of every drive: the time said and the time it took. */
    private val onArrived: (com.drivemate.app.data.ArrivalLog.Drive) -> Unit = {},
    /** What the driver wants to keep off (the engine's flags), for a drive carried on later. */
    val avoid: Int = 0,
    stops: List<SavedPlace> = emptyList(),
    /** The place as it was asked for: the drive may go to a door of it. Null: not known. */
    val asked: SavedPlace? = null,
) {
    data class Ui(
        /** Stops still to be made, the next first. */
        val stops: List<SavedPlace> = emptyList(),
        /** A limit on the way that this vehicle is over, in words. */
        val limitText: String? = null,
        /** Weather to know about on the rest of the way, the nearest first. */
        val weather: List<com.drivemate.app.online.Weather.Warning> = emptyList(),
        val state: Navigation.State? = null,
        /** Where TomTom's map says something else than ours, all along this route. */
        val differs: List<Navigation.Ahead> = emptyList(),
        val plannedS: Double = 0.0,
        val actualS: Double? = null,
        val routeChanged: Boolean = false,
        val steps: List<Navigation.Step> = emptyList(),
        val passes: List<Navigation.Pass> = emptyList(),
        val speedMph: Int = 0,
        val overLimit: Boolean = false,
        /** The way the car points, for the compass. */
        val headingDeg: Double = 0.0,
        val newRouteUntil: Long = 0L,
        val gpsLost: Boolean = false,
        /** What the position is worth. */
        val track: GpsFilter.Track = GpsFilter.Track.Tracked,
        /** Location services are off: no GPS at all until the driver turns them on. */
        val gpsOff: Boolean = false,
        /** Location permission was taken away during the drive. */
        val gpsDenied: Boolean = false,
        /** Live traffic delay on the rest of the route (online, with a TomTom key), or null. */
        val trafficDelayS: Double? = null,
        /** The whole drive on one line, for the screen's edge; null before the first position. */
        val rail: Navigation.Rail? = null,
        /** A faster way round, waiting for the driver's yes. */
        val faster: FasterWay? = null,
        /** Where the driver was going (for parking near it on arrival). */
        val toLat: Double = 0.0,
        val toLon: Double = 0.0,
        /** What a missed turn costs, in seconds, and for which step of [steps]; null: not known (yet). */
        val missS: Double? = null, val missStep: Int = -1, /** The driver wants to see it. */ val missShown: Boolean = false,
        /** Something to know for a little while, in words, and until when. */
        val notice: String? = null, val noticeUntil: Long = 0,
    ) {
        /** Too unsure of the place to say which lane: none is shown until it is known again. */
        val unsure: Boolean get() = gpsLost || track == GpsFilter.Track.Recovering || track == GpsFilter.Track.Held
    }

    /** Another way that is quicker now ([savesS] seconds, or null when not known), or gets round a closed road. */
    data class FasterWay(val savesS: Double?, val closed: Boolean, val untilMs: Long)

    private val lock = Any()
    @Volatile private var closed = false
    private val later = ArrayDeque<() -> Unit>()

    /** On the main thread: at once. From the drive's own: when [settle] is called there. */
    private fun toMain(tell: () -> Unit) {
        if (android.os.Looper.myLooper() == android.os.Looper.getMainLooper()) tell() else synchronized(later) { later.addLast(tell) }
    }

    private fun settle() {
        while (true) (synchronized(later) { later.removeFirstOrNull() } ?: return)()
    }

    /** Does [work], which may take as long as finding a route, off the main thread; then what came of it is told. Call on the main thread. */
    suspend fun <T> off(work: DriveController.() -> T): T {
        val done = withContext(THREAD) { work() }
        settle()
        return done
    }

    /** A position, from the GPS or from the filter. Call on the main thread. */
    suspend fun estimate(e: GpsFilter.Estimate, nowMs: Long) = off { onEstimate(e, nowMs) }

    private val liveAtStart = initialTraffic != null
    private var plannedM = 0.0
    @Volatile private var askedAt = -1e12.toLong()
    @Volatile private var last: GpsFilter.Estimate? = null

    /** Where to plan from when looking for a faster way; null when now is no time to ask (no position, off route, a turn close by, just asked). */
    fun placeToAsk(nowMs: Long): GpsFilter.Estimate? {
        val s = _ui.value.state ?: return null
        val e = last ?: return null
        if (!s.onRoute || s.arrived || e.coasting || _ui.value.faster != null || nowMs - askedAt < ASK_AGAIN_MS) return null
        return e.takeIf { s.toStepM > maxOf(it.speedMps, 8.0) * 15 }
    }

    /** The stops still to be made: lat, lon, ... */
    fun stops(): DoubleArray = _ui.value.stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray()

    /** Live trouble has been told to the engine: reroutes go round it. */
    fun useLive() = synchronized(lock) { if (!closed) navigation.useLive() }

    private var limitSaid: String? = null

    /** A new route is on: to the map, and a word if it goes through a limit that this vehicle is over (there was no other way). */
    private fun newRoute() {
        routeNo++
        missAsked = -1
        if (known.isNotEmpty()) navigation.setKnownTurns(known)
        differs = emptyList()
        val points = navigation.routePoints()
        val markers = navigation.routeMarkers()
        val lanes = navigation.routeLanes()
        route = points
        toMain { lateMarks = null; onRoute(points, markers, lanes) }
        val over = navigation.limitsOver().firstOrNull()?.text
        limitText = over
        if (over != null && over != limitSaid) voice.say("Careful. $over on this route")
        limitSaid = over
        charges = navigation.charges()
        findLandmarks()
    }

    /** Why the car is going this way, in a sentence. */
    @Volatile var why: String = ""

    /** Turns the driver knows, and what is told of each one that has been made. */
    @Volatile private var known: Set<Double> = emptySet()
    @Volatile var onTurn: (Double) -> Unit = {}
    fun knows(turns: Set<Double>) = synchronized(lock) { known = turns; if (!closed) navigation.setKnownTurns(turns) }

    /** Works out what missing a turn costs. Set by the app; off: it is not shown. */
    @Volatile var tellMissed = true
    private var missAsked = -1

    /** For the next turn, once it is not far off: on a thread of its own, as it takes as long as finding a route. */
    private fun askMissed(s: Navigation.State, speedMps: Double) {
        if (!tellMissed || !s.onRoute || s.offRoute || s.arrived || s.stepIndex < 1 || s.stepIndex == missAsked || s.toStepM > maxOf(speedMps, 10.0) * 90) return
        missAsked = s.stepIndex
        val work = navigation.missing(s.stepIndex) ?: return
        val mine = routeNo
        val step = s.stepIndex
        kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.Dispatchers.Default).launch {
            val costs = runCatching { work() }.getOrNull() ?: return@launch
            if (!closed && routeNo == mine) _ui.update { it.copy(missS = costs, missStep = step) }
        }
    }

    private var lookRound: ((List<String>, Double, Double, Double, Int) -> List<com.drivemate.app.engine.Search.Result>)? = null

    /** Looks for what can be seen near the turns, now and after every new route. [look]: the places of some kinds round a point. */
    fun landmarks(look: (List<String>, Double, Double, Double, Int) -> List<com.drivemate.app.engine.Search.Result>) = synchronized(lock) {
        lookRound = look
        if (!closed) findLandmarks()
    }

    /** On a thread of its own: directions do not wait for it, and do without until it is done. */
    private fun findLandmarks() {
        val look = lookRound ?: return
        val mine = routeNo
        val way = route
        val turns = navigation.steps.filter { it.type in TURNS }.map { it.atM }
        kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.Dispatchers.Default).launch {
            runCatching {
                val found = com.drivemate.app.data.Landmark.near(placesAt(way, turns), look)
                val marks = synchronized(lock) { if (closed || routeNo != mine) null else { navigation.setLandmarks(found); navigation.routeMarkers() } } ?: return@launch
                toMain { if (routeNo == mine) { lateMarks = marks; onMarkers?.invoke(marks) } }
            }
        }
    }

    /** Where along a way some distances are; these are in order. */
    private fun placesAt(way: DoubleArray, atM: List<Double>): List<Pair<Double, Double>> {
        val out = ArrayList<Pair<Double, Double>>()
        var along = 0.0
        var i = 1
        for (m in atM) {
            while (i < way.size / 2) {
                val len = com.drivemate.app.engine.Engine.distanceM(way[2 * i - 2], way[2 * i - 1], way[2 * i], way[2 * i + 1])
                if (along + len >= m) break
                along += len
                i++
            }
            if (i < way.size / 2) out += way[2 * i] to way[2 * i + 1]
        }
        return out
    }

    /** Zones and tolls that are still to come on this route, and what is told when the car has driven into one. */
    private var charges = emptyList<com.drivemate.app.data.RouteCharge>()
    @Volatile var onCharge: (com.drivemate.app.data.RouteCharge) -> Unit = {}

    /** Well into it, and moving: a car that turns off before a crossing has not been through. */
    private fun charged(s: Navigation.State, speedMps: Double) {
        if (charges.isEmpty() || !s.onRoute || s.offRoute || speedMps < 2.0) return
        val (now, later) = charges.partition { s.alongM > it.atM + 60 }
        if (now.isEmpty()) return
        charges = later
        toMain { now.forEach(onCharge) }
    }
    private var limitText: String? = null
    @Volatile private var route = DoubleArray(0)
    /** Counts the routes of this drive: what was to be said on the one before is not said on the next. */
    @Volatile private var routeNo = 0
    @Volatile private var along = 0.0

    /** A direction holds until its turn is behind the car; a notice for as long as the route it was for. */
    private fun speak(line: String, cue: Navigation.Cue?) {
        if (voice.alertsOnly && cue?.warning != true) return
        // Left out one by one; a closed road is always said.
        when (cue?.alert) {
            Navigation.Cue.Alert.LowerLimit -> if (com.drivemate.app.data.Alert.LowerLimit in voice.quiet) return
            Navigation.Cue.Alert.Trouble -> if (com.drivemate.app.data.Alert.Trouble in voice.quiet) return
            else -> {}
        }
        val mine = routeNo
        val until = cue?.untilM?.takeIf { cue.step >= 0 && it >= 0 }
        voice.say(line, priority = if (until != null) Priority.Direction else com.drivemate.app.data.Danger.of(cue?.alert)?.said ?: Priority.Notice,
            holds = { routeNo == mine && (until == null || along <= until) },
            sound = when {
                cue?.last == true -> com.drivemate.app.voice.Sound.Turn
                cue?.alert == Navigation.Cue.Alert.WrongWay || cue?.alert == Navigation.Cue.Alert.Closed || cue?.alert == Navigation.Cue.Alert.Camera -> com.drivemate.app.voice.Sound.Danger
                else -> com.drivemate.app.voice.Sound.None
            })
    }

    private val spotVoice = com.drivemate.app.data.SpotVoice()

    /** What the map says to look out for: each said once, and not on top of a direction. */
    private fun spots(s: Navigation.State, speedMps: Double) {
        if (!s.onRoute || s.offRoute || s.say.isNotEmpty() || s.stepIndex >= 0 && s.toStepM < (speedMps * 11).coerceIn(100.0, 350.0)) return // (the turn's own call is due then)
        spotVoice.next(s.spots, speedMps, voice.quiet)?.let { voice.say(it.say.orEmpty(), priority = com.drivemate.app.data.Danger.of(it).said) }
    }

    private var weatherSaid = setOf<com.drivemate.app.online.Weather.Kind>()

    /** The forecast for the way ahead; null: not known. Each kind of weather is said once, and stays on the screen until it is passed. */
    fun setWeather(w: List<com.drivemate.app.online.Weather.Warning>?) {
        if (w.orEmpty() == _ui.value.weather) return
        _ui.update { it.copy(weather = w.orEmpty()) }
        val new = w.orEmpty().firstOrNull { it.kind !in weatherSaid } ?: return
        weatherSaid = weatherSaid + w.orEmpty().map { it.kind }
        voice.say(new.text)
    }

    fun offer(f: FasterWay, nowMs: Long) {
        askedAt = nowMs
        _ui.update { it.copy(faster = f) }
        val mins = f.savesS?.let { (it / 60).toInt() } ?: 0
        voice.say(if (f.closed) "The road is closed ahead. There is a way round." else "There is a faster way. It saves about $mins minutes.")
    }

    /** A faster way is taken without asking: none is looked for again for a while. */
    fun taken(nowMs: Long) { askedAt = nowMs }

    /** Where the car was last known to be, for planning from there. */
    val place: GpsFilter.Estimate? get() = last

    /** A new route at once, for a reason of the driver's. False: none was found, and the old one stays. */
    fun replanNow(why: String? = null): Boolean = synchronized(lock) {
        val was = route
        takeFaster(why)
        !was.contentEquals(route)
    }

    fun correctLimit(mph: Int): Navigation.Difference? = synchronized(lock) { if (closed) null else navigation.correctLimit(mph) }

    fun tell(text: String) = voice.say(text)

    /** Said once, and on the screen for [forMs]. */
    fun notice(text: String, nowMs: Long, forMs: Long = 20_000) {
        voice.say(text)
        _ui.update { it.copy(notice = text, noticeUntil = nowMs + forMs) }
    }

    fun stay() {
        _ui.update { it.copy(faster = null) }
    }

    fun takeFaster(/** Why, when it was not offered on the screen. */ reason: String? = null): Unit = synchronized(lock) {
        if (closed) return
        val e = last
        val done = e != null && navigation.replan(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN)
        if (done) {
            why = if (_ui.value.state?.offRoute == true) com.drivemate.app.data.Why.LEFT_ROUTE else reason ?: _ui.value.faster?.let { com.drivemate.app.data.Why.faster(it.savesS, it.closed) } ?: com.drivemate.app.data.Why.BLOCKED
            voice.cancel()
            trafficAt = 0L
            newRoute()
        }
        val steps = navigation.steps
        val passes = navigation.passes
        _ui.update { it.copy(faster = null, steps = steps, passes = passes, routeChanged = it.routeChanged || done, trafficDelayS = if (done) null else it.trafficDelayS) }
    }

    private val _ui = MutableStateFlow(Ui(stops = stops, steps = navigation.steps, passes = navigation.passes, toLat = toLat, toLon = toLon))
    private val startMs = android.os.SystemClock.elapsedRealtime()

    /** How long this drive has been going on. */
    val minutes: Int get() = ((android.os.SystemClock.elapsedRealtime() - startMs) / 60_000).toInt()

    /** The route's points now (for the traffic refresh). */
    fun routePoints(): DoubleArray = route

    /** Adds a stop, before any others. Null when planned, else why not. */
    fun addStop(p: SavedPlace): String? = setStops(listOf(p) + _ui.value.stops)

    /** All the stops still to be made, in this order: the route goes through each to the destination. Null when planned, else why not. */
    fun setStops(stops: List<SavedPlace>): String? = synchronized(lock) {
        if (closed) return "Not driving"
        val s = _ui.value.state ?: return "Waiting for your position"
        val e = last
        if (stops.size > MOST_STOPS) return "No more than $MOST_STOPS stops"
        val error = navigation.setStops(stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), s.snappedLat, s.snappedLon,
            if (e != null && e.speedMps >= 3.0) e.headingDeg else Double.NaN)
        if (error == null) {
            if (stops.isNotEmpty()) why = com.drivemate.app.data.Why.STOPS
            voice.cancel()
            trafficAt = 0L
            newRoute()
            val steps = navigation.steps
            val passes = navigation.passes
            _ui.update { it.copy(steps = steps, passes = passes, routeChanged = true, stops = stops, faster = null, trafficDelayS = null) }
        }
        error
    }

    /** How far along the route the car is, for the traffic refresh. */
    fun alongM(): Double = _ui.value.state?.alongM ?: 0.0

    /** When the live traffic shown was fetched; 0 when there is none. */
    @Volatile private var trafficAt = 0L

    /**
     * New live traffic for the route [on] from [alongM] on; dropped if the route has changed since. With no
     * answer the last one is kept while it is still worth something, then the usual delay for the time of day counts again.
     */
    fun setTraffic(on: DoubleArray, t: com.drivemate.app.online.TrafficResult?, alongM: Double, nowMs: Long): Unit = synchronized(lock) {
        if (closed || !on.contentEquals(route)) return
        if (t == null && nowMs - trafficAt < TRAFFIC_OLD_MS) return
        trafficAt = if (t == null) 0L else nowMs
        navigation.setDelays(t, alongM)
        if (t == null) _ui.update { it.copy(trafficDelayS = null) }
    }

    /** Live traffic is known for the route now. */
    val hasTraffic get() = trafficAt > 0L

    fun clearTraffic(): Unit = synchronized(lock) {
        if (closed) return
        trafficAt = 0L
        navigation.setDelays(null, 0.0)
        _ui.update { it.copy(trafficDelayS = null) }
    }

    /** Live trouble on the route [on] (its points); dropped if the route has changed since. */
    fun setIncidents(on: DoubleArray, laid: DoubleArray): Unit = synchronized(lock) {
        if (!closed && on.contentEquals(route)) navigation.setIncidents(laid)
    }

    /** Speed limits and lanes from online for the route [on]; dropped if the route has changed since. */
    fun setRoadFacts(on: DoubleArray, facts: com.drivemate.app.online.TrafficLayer.LaidFacts): Unit = synchronized(lock) {
        if (closed || !on.contentEquals(route)) return
        navigation.setProvider(facts)
        val ahead = navigation.differencesAhead()
        val lanes = navigation.routeLanes()
        val steps = navigation.steps
        val passes = navigation.passes
        differs = ahead
        toMain { onLanes(lanes); onAhead(ahead) }
        _ui.update { it.copy(steps = steps, passes = passes, differs = ahead) }
    }

    /** What is on the route once its landmarks are known, for the map: they are looked for while the drive has begun. */
    var onMarkers: ((DoubleArray) -> Unit)? = null
        set(v) { field = v; lateMarks?.let { v?.invoke(it) } }
    private var lateMarks: DoubleArray? = null

    /** The lanes on the route, with TomTom's, for the map. */
    var onLanes: (ByteArray) -> Unit = {}

    /** Where TomTom's map and ours disagree on the route now, for the map. */
    var onAhead: (List<Navigation.Ahead>) -> Unit = {}
    private var differs = emptyList<Navigation.Ahead>()

    /** Called with every place so far where the maps disagree, each time there is another. */
    var onDifferences: (List<Navigation.Difference>) -> Unit = {}
    private var differences = 0
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var wasOver = false
    private var offSaid = false
    private var overSince = -1.0
    private var movingSince = 0L
    private var learned = false

    init {
        route = navigation.routePoints()
        if (initialTraffic != null) setTraffic(route, initialTraffic, 0.0, android.os.SystemClock.elapsedRealtime())
        newRoute()
    }

    /** On the thread it is called on; [estimate] is for the app. */
    fun onEstimate(e: GpsFilter.Estimate, nowMs: Long): Unit = synchronized(lock) {
        if (closed) return
        // The GPS says other things too (how many satellites it hears), and then with the place it said before. The engine counts places in a
        // row to tell that the car has left the route: one that comes twice must not count twice.
        if (e.tSeconds == last?.tSeconds) return
        // With live traffic its delay is added to clear roads; without, the usual delay for the time is in the time.
        val now = com.drivemate.app.engine.TripConditions.now(pace)
        navigation.setConditions(if (trafficAt == 0L) now else com.drivemate.app.engine.TripConditions.quiet(pace))
        if (movingSince == 0L && e.speedMps > 2.0) movingSince = android.os.SystemClock.elapsedRealtime()
        navigation.setSpeech(voice.leadS, voice.sayBends, voice.cameras, voice.brief && !voice.alertsOnly, voice.soundS, voice.more)
        navigation.setAutoReroute(voice.autoReroute)
        val s = navigation.update(e)
        if (closed) return // ended meanwhile: nothing more is said
        if (s.offRoute && !offSaid && !voice.autoReroute) voice.say("You are off the route. Tap for a new one.")
        offSaid = s.offRoute
        if (s.rerouted) {
            voice.cancel() // what was still to be said was for the old route
            trafficAt = 0L // so was the traffic
            why = com.drivemate.app.data.Why.LEFT_ROUTE
            newRoute()
        }
        along = s.alongM
        s.say.forEachIndexed { i, line -> speak(line, s.cues.getOrNull(i)) }
        spots(s, e.speedMps)
        charged(s, e.speedMps)
        if (s.turnMade > 0) s.turnMade.let { t -> toMain { onTurn(t) } }
        askMissed(s, e.speedMps)
        if (s.differences > differences) {
            differences = s.differences
            val all = navigation.differences()
            toMain { onDifferences(all) }
        }
        val mph = (e.speedMps * 2.236936).toInt()
        // Over the limit: speed shown red, one soft chime when it starts. From when on is the driver's choice.
        // Only a speed that can be relied on, and that has lasted: one fix over the line is as likely the GPS as the car.
        val above = s.speedLimitMph > 0 && mph > voice.speedWarning.allowed(s.speedLimitMph) && e.track == GpsFilter.Track.Tracked
        overSince = if (!above) -1.0 else if (overSince < 0) e.tSeconds else overSince
        val over = above && (wasOver || e.tSeconds - overSince >= OVER_FOR_S || mph > voice.speedWarning.allowed(s.speedLimitMph) + 4)
        if (over && !wasOver) voice.chime()
        wasOver = over
        last = e
        if (plannedM == 0.0) plannedM = s.remainingM
        val prev = _ui.value
        if (s.arrived && !learned) {
            learned = true
            // Only a whole drive on one route says how good our time was. Not one with a stop added or a new route.
            val took = (android.os.SystemClock.elapsedRealtime() - movingSince) / 1000.0
            if (movingSince > 0 && !prev.routeChanged && !s.rerouted && plannedSeconds >= 180.0) toMain { onLearned(took / (plannedSeconds / pace)) }
            if (movingSince > 0) toMain { onArrived(com.drivemate.app.data.ArrivalLog.Drive(nowMs, plannedSeconds, took, plannedM, liveAtStart, !prev.routeChanged && !s.rerouted)) }
        }
        val steps = navigation.steps
        val passes = navigation.passes
        val rail = if (s.onRoute && !s.arrived) navigation.rail(RAIL_GAP) else null
        // The main thread may put a notice or an offer up meanwhile: made from what is there now, not from what was there before.
        _ui.update { prev -> Ui(
            state = s, differs = differs,
            plannedS = plannedSeconds,
            actualS = prev.actualS ?: if (s.arrived) (android.os.SystemClock.elapsedRealtime() - startMs) / 1000.0 else null,
            routeChanged = prev.routeChanged || s.rerouted,
            steps = steps, passes = passes,
            speedMph = mph,
            overLimit = over,
            headingDeg = if (e.speedMps > 1.5 && !e.headingDeg.isNaN()) e.headingDeg else prev.headingDeg,
            newRouteUntil = if (s.rerouted) nowMs + 4000 else prev.newRouteUntil,
            gpsLost = e.coasting, track = e.track,
            trafficDelayS = s.liveDelayS, rail = rail,
            missS = prev.missS.takeIf { prev.missStep == s.stepIndex && !s.rerouted }, missStep = if (s.rerouted) -1 else prev.missStep, missShown = tellMissed,
            faster = prev.faster?.takeIf { nowMs < it.untilMs && !s.rerouted && !s.arrived },
            toLat = toLat, toLon = toLon, gpsOff = prev.gpsOff, gpsDenied = prev.gpsDenied, stops = prev.stops.takeLast(s.stopsLeft), limitText = limitText, notice = prev.notice?.takeIf { nowMs < prev.noticeUntil }, noticeUntil = prev.noticeUntil, weather = prev.weather.filter { it.alongM > s.alongM || s.rerouted },
        ) }
    }

    /** Location status from the GPS source. Called every second, and when it changes. */
    fun gpsStatus(providerOn: Boolean, permitted: Boolean) {
        val cur = _ui.value
        if (cur.gpsOff == !providerOn && cur.gpsDenied == !permitted) return
        _ui.update { it.copy(gpsOff = !providerOn, gpsDenied = !permitted) }
    }

    fun close() {
        voice.cancel()
        // Not on the main thread: a route may be being planned this moment, and the engine can only go after it.
        closed = true
        THREAD.executor.execute { synchronized(lock) { navigation.close() } }
        synchronized(later) { later.clear() }
    }

    private companion object {
        /** The one thread of all drives: there is only ever one. */
        val THREAD = java.util.concurrent.Executors.newSingleThreadExecutor { r -> Thread(r, "DriveMate drive").apply { isDaemon = true } }.asCoroutineDispatcher()

        const val MOST_STOPS = 100
        val TURNS = setOf(Navigation.Maneuver.Left, Navigation.Maneuver.Right, Navigation.Maneuver.SharpLeft, Navigation.Maneuver.SharpRight)
        /** Over the limit for this long before anything is said of it, unless it is by a lot. */
        const val OVER_FOR_S = 2.0
        /** Pictures of 25 dp on the shortest line the screen shows (180 dp). */
        const val RAIL_GAP = 0.14
        /** After asking, whatever the answer, it is left alone for a while. */
        const val ASK_AGAIN_MS = 10 * 60_000L

        /** Live traffic with no news for this long is not used any more. */
        const val TRAFFIC_OLD_MS = 10 * 60_000L
    }
}
