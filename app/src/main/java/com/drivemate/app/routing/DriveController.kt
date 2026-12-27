package com.drivemate.app.routing

import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.voice.Priority
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** One drive: feeds GPS estimates to the navigator, speaks its prompts, and chimes once when over the limit. */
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
        /** Something to know for a little while, in words, and until when. */
        val notice: String? = null, val noticeUntil: Long = 0,
    ) {
        /** Too unsure of the place to say which lane: none is shown until it is known again. */
        val unsure: Boolean get() = gpsLost || track == GpsFilter.Track.Recovering || track == GpsFilter.Track.Held
    }

    /** Another way that is quicker now ([savesS] seconds, or null when not known), or gets round a closed road. */
    data class FasterWay(val savesS: Double?, val closed: Boolean, val untilMs: Long)

    private val liveAtStart = initialTraffic != null
    private var plannedM = 0.0
    private var askedAt = -1e12.toLong()
    private var last: GpsFilter.Estimate? = null

    /** Where to plan from when looking for a faster way; null when now is no time to ask (no position, off route, a turn close by, just asked). */
    fun placeToAsk(nowMs: Long): GpsFilter.Estimate? {
        val s = _ui.value.state ?: return null
        val e = last ?: return null
        if (!s.onRoute || s.arrived || e.coasting || _ui.value.faster != null || nowMs - askedAt < ASK_AGAIN_MS) return null
        return e.takeIf { s.toStepM > maxOf(it.speedMps, 8.0) * 15 }
    }

    /** The stops still to be made: lat, lon, ... */
    fun stops(): DoubleArray = navigation.stops()

    /** Live trouble has been told to the engine: reroutes go round it. */
    fun useLive() = navigation.useLive()

    private var limitSaid: String? = null

    /** A new route is on: to the map, and a word if it goes through a limit that this vehicle is over (there was no other way). */
    private fun newRoute() {
        routeNo++
        spotsSaid.clear()
        onRoute(navigation.routePoints(), navigation.routeMarkers(), navigation.routeLanes())
        val over = navigation.limitsOver().firstOrNull()?.text
        limitText = over
        if (over != null && over != limitSaid) voice.say("Careful. $over on this route")
        limitSaid = over
    }
    private var limitText: String? = null
    /** Counts the routes of this drive: what was to be said on the one before is not said on the next. */
    @Volatile private var routeNo = 0
    @Volatile private var along = 0.0

    /** A direction holds until its turn is behind the car; a notice for as long as the route it was for. */
    private fun speak(line: String, cue: Navigation.Cue?) {
        if (voice.alertsOnly && cue?.warning != true) return
        // Left out one by one. What cannot be told from its words is live trouble; a closed road is always said.
        if (cue?.warning == true) {
            val lower = line.startsWith("Speed limit ")
            val other = lower || line.startsWith("Speed camera") || line.startsWith("Average speed cameras") || line.startsWith("Very sharp") || line.startsWith("Road closed")
            if (lower && com.drivemate.app.data.Alert.LowerLimit in voice.quiet || !other && com.drivemate.app.data.Alert.Trouble in voice.quiet) return
        }
        val mine = routeNo
        val until = cue?.untilM?.takeIf { cue.step >= 0 && it >= 0 }
        val urgent = line.startsWith("Speed camera") || line.startsWith("Average speed cameras") || line.startsWith("Road closed")
        voice.say(line, priority = if (until != null) Priority.Direction else if (urgent) Priority.Urgent else Priority.Notice,
            holds = { routeNo == mine && (until == null || along <= until) })
    }

    private val spotsSaid = mutableListOf<Pair<com.drivemate.app.data.Alert, Double>>()

    /** A level crossing, a camera at traffic lights, a school when children are about: each said once, when nothing else is being said. */
    private fun spots(s: Navigation.State, speedMps: Double) {
        if (!s.onRoute || s.offRoute || s.say.isNotEmpty()) return
        val reach = (speedMps * 15).coerceIn(150.0, 400.0)
        // Not on top of a direction: the turn is told first.
        if (s.stepIndex >= 0 && s.toStepM < 150.0) return
        val a = com.drivemate.app.data.Alert.LevelCrossing to s.nextLevelCrossingM
        val b = com.drivemate.app.data.Alert.RedLight to s.nextRedLightM
        val school = com.drivemate.app.data.Alert.School to s.nextSchoolM
        for ((kind, inM) in listOf(a, b, school)) {
            if (inM < 40.0 || inM > reach || kind in voice.quiet) continue
            if (kind == com.drivemate.app.data.Alert.School && !com.drivemate.app.data.schoolTime(java.time.LocalDateTime.now())) continue
            if (spotsSaid.any { it.first == kind && kotlin.math.abs(it.second - (s.alongM + inM)) < 60.0 }) continue
            spotsSaid += kind to s.alongM + inM
            voice.say(when (kind) {
                com.drivemate.app.data.Alert.LevelCrossing -> "Level crossing ahead"
                com.drivemate.app.data.Alert.RedLight -> "Red-light camera ahead"
                else -> "School ahead"
            })
            return
        }
    }

    private var weatherSaid = setOf<com.drivemate.app.online.Weather.Kind>()

    /** The forecast for the way ahead; null: not known. Each kind of weather is said once, and stays on the screen until it is passed. */
    fun setWeather(w: List<com.drivemate.app.online.Weather.Warning>?) {
        if (w.orEmpty() == _ui.value.weather) return
        _ui.value = _ui.value.copy(weather = w.orEmpty())
        val new = w.orEmpty().firstOrNull { it.kind !in weatherSaid } ?: return
        weatherSaid = weatherSaid + w.orEmpty().map { it.kind }
        voice.say(new.text)
    }

    fun offer(f: FasterWay, nowMs: Long) {
        askedAt = nowMs
        _ui.value = _ui.value.copy(faster = f)
        val mins = f.savesS?.let { (it / 60).toInt() } ?: 0
        voice.say(if (f.closed) "The road is closed ahead. There is a way round." else "There is a faster way. It saves about $mins minutes.")
    }

    /** A faster way is taken without asking: none is looked for again for a while. */
    fun taken(nowMs: Long) { askedAt = nowMs }

    /** Where the car was last known to be, for planning from there. */
    val place: GpsFilter.Estimate? get() = last

    /** A new route at once, for a reason of the driver's. False: none was found, and the old one stays. */
    fun replanNow(): Boolean {
        val was = navigation.routePoints()
        takeFaster()
        return !was.contentEquals(navigation.routePoints())
    }

    fun correctLimit(mph: Int): Navigation.Difference? = navigation.correctLimit(mph)

    fun tell(text: String) = voice.say(text)

    /** Said once, and on the screen for [forMs]. */
    fun notice(text: String, nowMs: Long, forMs: Long = 20_000) {
        voice.say(text)
        _ui.value = _ui.value.copy(notice = text, noticeUntil = nowMs + forMs)
    }

    fun stay() {
        _ui.value = _ui.value.copy(faster = null)
    }

    fun takeFaster() {
        val e = last
        val done = e != null && navigation.replan(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN)
        if (done) {
            voice.cancel()
            trafficAt = 0L
            newRoute()
        }
        _ui.value = _ui.value.copy(faster = null, steps = navigation.steps, passes = navigation.passes, routeChanged = _ui.value.routeChanged || done, trafficDelayS = if (done) null else _ui.value.trafficDelayS)
    }

    private val _ui = MutableStateFlow(Ui(stops = stops, steps = navigation.steps, passes = navigation.passes, toLat = toLat, toLon = toLon))
    private val startMs = android.os.SystemClock.elapsedRealtime()

    /** How long this drive has been going on. */
    val minutes: Int get() = ((android.os.SystemClock.elapsedRealtime() - startMs) / 60_000).toInt()

    /** The route's points now (for the traffic refresh). */
    fun routePoints(): DoubleArray = navigation.routePoints()

    /** Adds a stop, before any others. Null when planned, else why not. */
    fun addStop(p: SavedPlace): String? = setStops(listOf(p) + _ui.value.stops)

    /** All the stops still to be made, in this order: the route goes through each to the destination. Null when planned, else why not. */
    fun setStops(stops: List<SavedPlace>): String? {
        val s = _ui.value.state ?: return "Waiting for your position"
        val e = last
        if (stops.size > MOST_STOPS) return "No more than $MOST_STOPS stops"
        val error = navigation.setStops(stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), s.snappedLat, s.snappedLon,
            if (e != null && e.speedMps >= 3.0) e.headingDeg else Double.NaN)
        if (error == null) {
            voice.cancel()
            trafficAt = 0L
            newRoute()
            _ui.value = _ui.value.copy(steps = navigation.steps, passes = navigation.passes, routeChanged = true, stops = stops, faster = null, trafficDelayS = null)
        }
        return error
    }

    /** How far along the route the car is, for the traffic refresh. */
    fun alongM(): Double = _ui.value.state?.alongM ?: 0.0

    /** When the live traffic shown was fetched; 0 when there is none. */
    @Volatile private var trafficAt = 0L

    /**
     * New live traffic for the route [on] from [alongM] on; dropped if the route has changed since. With no
     * answer the last one is kept while it is still worth something, then the usual delay for the time of day counts again.
     */
    fun setTraffic(on: DoubleArray, t: com.drivemate.app.online.TrafficResult?, alongM: Double, nowMs: Long) {
        if (!on.contentEquals(navigation.routePoints())) return
        if (t == null && nowMs - trafficAt < TRAFFIC_OLD_MS) return
        trafficAt = if (t == null) 0L else nowMs
        navigation.setDelays(t, alongM)
        if (t == null) _ui.value = _ui.value.copy(trafficDelayS = null)
    }

    /** Live traffic is known for the route now. */
    val hasTraffic get() = trafficAt > 0L

    fun clearTraffic() {
        trafficAt = 0L
        navigation.setDelays(null, 0.0)
        _ui.value = _ui.value.copy(trafficDelayS = null)
    }

    /** Live trouble on the route [on] (its points); dropped if the route has changed since. */
    fun setIncidents(on: DoubleArray, laid: DoubleArray) {
        if (on.contentEquals(navigation.routePoints())) navigation.setIncidents(laid)
    }

    /** Speed limits and lanes from online for the route [on]; dropped if the route has changed since. */
    fun setRoadFacts(on: DoubleArray, facts: com.drivemate.app.online.TrafficLayer.LaidFacts) {
        if (!on.contentEquals(navigation.routePoints())) return
        navigation.setProvider(facts)
        _ui.value = _ui.value.copy(steps = navigation.steps, passes = navigation.passes)
    }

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
        if (initialTraffic != null) setTraffic(navigation.routePoints(), initialTraffic, 0.0, android.os.SystemClock.elapsedRealtime())
        newRoute()
    }

    fun onEstimate(e: GpsFilter.Estimate, nowMs: Long) {
        // With live traffic its delay is added to clear roads; without, the usual delay for the time is in the time.
        val now = com.drivemate.app.engine.TripConditions.now(pace)
        navigation.setConditions(if (trafficAt == 0L) now else com.drivemate.app.engine.TripConditions.quiet(pace))
        if (movingSince == 0L && e.speedMps > 2.0) movingSince = android.os.SystemClock.elapsedRealtime()
        navigation.setSpeech(voice.leadS, voice.sayBends, voice.cameras, voice.brief && !voice.alertsOnly)
        navigation.setAutoReroute(voice.autoReroute)
        val s = navigation.update(e)
        if (s.offRoute && !offSaid && !voice.autoReroute) voice.say("You are off the route. Tap for a new one.")
        offSaid = s.offRoute
        if (s.rerouted) {
            voice.cancel() // what was still to be said was for the old route
            trafficAt = 0L // so was the traffic
            newRoute()
        }
        along = s.alongM
        s.say.forEachIndexed { i, line -> speak(line, s.cues.getOrNull(i)) }
        spots(s, e.speedMps)
        if (s.differences > differences) {
            differences = s.differences
            onDifferences(navigation.differences())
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
            if (movingSince > 0 && !prev.routeChanged && !s.rerouted && plannedSeconds >= 180.0) onLearned(took / (plannedSeconds / pace))
            if (movingSince > 0) onArrived(com.drivemate.app.data.ArrivalLog.Drive(nowMs, plannedSeconds, took, plannedM, liveAtStart, !prev.routeChanged && !s.rerouted))
        }
        _ui.value = Ui(
            state = s,
            plannedS = plannedSeconds,
            actualS = prev.actualS ?: if (s.arrived) (android.os.SystemClock.elapsedRealtime() - startMs) / 1000.0 else null,
            routeChanged = prev.routeChanged || s.rerouted,
            steps = navigation.steps, passes = navigation.passes,
            speedMph = mph,
            overLimit = over,
            headingDeg = if (e.speedMps > 1.5 && !e.headingDeg.isNaN()) e.headingDeg else prev.headingDeg,
            newRouteUntil = if (s.rerouted) nowMs + 4000 else prev.newRouteUntil,
            gpsLost = e.coasting, track = e.track,
            trafficDelayS = s.liveDelayS, rail = if (s.onRoute && !s.arrived) navigation.rail(RAIL_GAP) else null,
            faster = prev.faster?.takeIf { nowMs < it.untilMs && !s.rerouted && !s.arrived },
            toLat = toLat, toLon = toLon, stops = prev.stops.takeLast(s.stopsLeft), limitText = limitText, notice = prev.notice?.takeIf { nowMs < prev.noticeUntil }, noticeUntil = prev.noticeUntil, weather = prev.weather.filter { it.alongM > s.alongM || s.rerouted },
        )
    }

    /** Location status from the GPS source. Called every second, and when it changes. */
    fun gpsStatus(providerOn: Boolean, permitted: Boolean) {
        val cur = _ui.value
        if (cur.gpsOff == !providerOn && cur.gpsDenied == !permitted) return
        _ui.value = cur.copy(gpsOff = !providerOn, gpsDenied = !permitted)
    }

    fun close() {
        voice.cancel()
        navigation.close()
    }

    private companion object {
        const val MOST_STOPS = 100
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
