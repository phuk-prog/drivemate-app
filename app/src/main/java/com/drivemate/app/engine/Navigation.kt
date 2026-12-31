package com.drivemate.app.engine

/**
 * The engine's navigator: follows the car along the route, says what to do and when, and plans a new route
 * at once, offline, when the driver leaves it. Not thread-safe: use from one thread.
 */
class Navigation(core: RoutingCore, ways: WayDetails) : AutoCloseable {
    enum class Maneuver {
        Depart, Continue, SlightLeft, SlightRight, Left, Right, SharpLeft, SharpRight, UTurn,
        KeepLeft, KeepRight, Roundabout, MiniRoundabout, ExitLeft, ExitRight, Join, Arrive,
    }

    /** How a road number is drawn, as on UK signs: motorway blue, primary green, others white. */
    enum class RefStyle { None, Motorway, Primary, Other }

    data class Step(
        val type: Maneuver,
        val roundaboutExit: Int,
        val road: String,
        val ref: String,
        val refStyle: RefStyle,
        val towards: String,
        val text: String,
        val laneArrows: List<String>,
        val laneUse: List<Boolean>,
        val turnDeg: Double,
        val atM: Double,
        /** Motorway junction number at a slip-road exit, "" if not known. */
        val junction: String = "",
        /** Roundabouts: arms passed or taken, as clock degrees with the entry at 180 (bottom). */
        val ringArmsDeg: List<Double> = emptyList(),
        /** The arm taken, or -1 when unknown. */
        val ringExitDeg: Double = -1.0,
        /** Where a roundabout or slip road is left (distance from the start). */
        val leaveAtM: Double = 0.0,
        val branches: List<Double> = emptyList(),
        /** Per lane: the arrow to follow of those painted there, "" when the lane is not to be used. */
        val laneFollow: List<String> = emptyList(),
        /** Per lane: whether it also suits the turn after this one. */
        val laneBest: List<Boolean> = laneUse,
        val lanesUsual: Boolean = false,
        /** Fast roads: the lanes as they open on the way there; empty when they are always [lanes]. */
        val stages: List<Lanes> = emptyList(),
        /** A roundabout whose paint is known all the way round: one lane leads from the way in to the way out. */
        val ringPlan: RingPlan? = null,
    ) {
        /** The lanes that are on the road at [stage], or null where it has others. */
        fun lanesAt(stage: Int): Lanes? = if (stages.isEmpty()) lanes else stages.getOrNull(stage)

        /** The angle to draw the turn at: the road's own, kept to what the words say. */
        val arrowDeg: Double get() = arrowDeg(type, turnDeg)
        val lanes: Lanes? get() = if (laneArrows.isEmpty()) null else Lanes(laneArrows, laneUse, laneFollow, laneBest, lanesUsual)
    }

    /** From the left, from 1: the lane to come in by, of [entry], and the one to leave by; [most]: the most lanes there are on the way round. */
    data class RingPlan(val inLane: Int, val outLane: Int, val entry: Int, val most: Int)

    /** What is painted on the road, left to right, and which of it to use. */
    data class Lanes(
        val arrows: List<String>, val use: List<Boolean>, val follow: List<String> = emptyList(), val best: List<Boolean> = use,
        /** The map does not know what is painted: this is the lane that is always right for that side. */
        val usual: Boolean = false,
    )

    /** A junction to go straight through where some lanes leave the road: nothing to do, only the right lanes to be in. */
    data class Pass(val road: String, val lanes: Lanes, val stages: List<Lanes> = emptyList(),
        /** On a roundabout, at one of its ways out: 1 stay on it, 2 leave here; else 0. */
        val ring: Int = 0) {
        fun lanesAt(stage: Int): Lanes = stages.getOrNull(stage) ?: lanes

        /** "Stay on the M6" on a motorway, where lanes peel off to an exit; "Straight on" at any other junction. */
        fun label(motorway: Boolean) = if (ring == 1) "Stay on the roundabout" else if (ring == 2) "Leave here" else if (motorway && road.isNotBlank()) "Stay on $road" else "Straight on"
    }

    /** Somewhere on this drive where our map and the online service disagree. */
    data class Difference(
        val lanes: Boolean, val rank: Int, val road: String, val way: Long, val oneWay: Boolean, val headingDeg: Double,
        /** Our map's limit (0: none), or its lanes ("left|through", "": none). */
        val mapMph: Int, val mapLanes: String,
        /** The road, as driven: "lat,lon;lat,lon;...". */
        val points: String,
        /** What the online service says: only for the question after the drive. 0 and "": not known (any more). */
        val theirMph: Int = 0, val theirLanes: String = "",
        /** Neither a limit nor lanes: "toll", "unpaved" or "number", and what each map says of it, in words. */
        val what: String = "", val mapSays: String = "", val theirSays: String = "",
    ) {
        /** What our map says, and what the other does, in a few words each. */
        val ours: String get() = if (what.isNotEmpty()) mapSays else if (lanes) (if (mapLanes.isEmpty()) "no lanes" else "${mapLanes.split('|').size} lanes") else if (mapMph > 0) "$mapMph mph" else "no limit"
        val theirs: String get() = if (what.isNotEmpty()) theirSays else if (lanes) (if (theirLanes.split('|').size == mapLanes.split('|').size) "other arrows" else "${theirLanes.split('|').size} lanes") else "$theirMph mph"

        /** How long the stretch is. */
        val metres: Double get() = points.split(';').mapNotNull { p -> p.split(',').mapNotNull { it.toDoubleOrNull() }.takeIf { it.size == 2 } }.zipWithNext { a, b -> Engine.distanceM(a[0], a[1], b[0], b[1]) }.sum()
    }

    /** What a line to say is about: a direction for [step] of the [route]th route, of no use past [untilM] along it; a warning (step -2), or a notice (step -1). */
    data class Cue(val route: Int, val step: Int, val untilM: Double, /** Which warning it is. */ val alert: Alert = Alert.None, /** The last full call before a turn. */ val last: Boolean = false) {
        val warning: Boolean get() = step == -2

        /** In the engine's order (dm::Navigator::Alert). */
        enum class Alert { None, Camera, LowerLimit, Bend, Trouble, Closed, WrongWay }
    }

    data class State(
        val active: Boolean,
        val stepIndex: Int,
        val toStepM: Double,
        val thenIndex: Int,
        val roundaboutExitsPassed: Int,
        val speedLimitMph: Int,
        val remainingM: Double,
        val remainingS: Double,
        val offRoute: Boolean,
        val rerouted: Boolean,
        val arrived: Boolean,
        val roadName: String,
        val roadRef: String,
        val roadRefStyle: RefStyle,
        val say: List<String>,
        /** The car's place on the route (what the map shows), and how far along it. */
        val snappedLat: Double,
        val snappedLon: Double,
        val alongM: Double,
        val onRoute: Boolean,
        /** From the next step to the one after it (only meaningful when [thenIndex] >= 0). */
        val thenGapM: Double = 0.0,
        val lowerLimitMph: Int = 0,
        /** A speed that is only advised here, below the limit; 0: none. */
        val advisedMph: Int = 0,
        /** Two roads part here and the car is more likely on the other one: soon there is a new route. */
        val forkDoubt: Boolean = false,
        val lowerLimitInM: Double = 0.0,
        val sectionMph: Double = 0.0,
        val sectionActive: Boolean = false,
        /** To the end of the average-speed section; its limit (0: unknown, or it changes); whether it was measured from its start; no signal just now. */
        val sectionLeftM: Double = 0.0,
        val sectionLimitMph: Int = 0,
        val sectionWhole: Boolean = true,
        val sectionWaiting: Boolean = false,
        /** The nearest speed camera ahead (metres), or -1; and how many are ahead within 2 km. */
        val nextCameraM: Double = -1.0,
        val camerasAhead: Int = 0,
        /** The nearest traffic lights ahead (metres, within 1 km), or -1; and how many are ahead. */
        val nextSignalM: Double = -1.0,
        val signalsAhead: Int = 0,
        /** The nearest speed hump or bump ahead (metres, within 500 m), or -1; and how many are ahead. */
        val nextHumpM: Double = -1.0,
        val humpsAhead: Int = 0,
        /** What else to look out for: the nearest of each kind, within 800 m. */
        val spots: List<com.drivemate.app.data.RoadSpot> = emptyList(),
        /** Live trouble ahead on the route (online): "Queue: crash", or "" for none; how far to it, and the delay. */
        val trouble: String = "",
        val troubleInM: Double = -1.0,
        val troubleDelayS: Double = 0.0,
        val roadClosed: Boolean = false,
        /** How many [differences] there are so far. */
        val differences: Int = 0,
        /** Live delay still ahead on the route (seconds), or null when it is not known. Not in [remainingS]. */
        val liveDelayS: Double? = null,
        /** Lanes are shown from this far off. */
        val laneRangeM: Double = 400.0,
        /** The next of [passes] when its lanes are the ones to show now, or -1; and how far to it. */
        val passIndex: Int = -1,
        val toPassM: Double = 0.0,
        /** The route goes the other way and there is no way on: turn round first. */
        val turnRound: Boolean = false,
        /** Which of the stages of the pass on the screen, or else of the next step, the car is in; -1: before the first. */
        val laneStage: Int = 0,
        /** The next bend too tight for the speed now: 2 sharp, 3 a hairpin; 0 none. */
        val bendKind: Int = 0,
        val bendRight: Boolean = false,
        val bendInM: Double = -1.0,
        /** Stops still to be made, and how far and how long (without live delays) to the next, or -1. */
        val stopsLeft: Int = 0,
        val toStopM: Double = -1.0,
        val toStopS: Double = -1.0,
        /** Along a one-way road against its traffic, as far as can be told. */
        val wrongWay: Boolean = false,
        /** Other roads to the same side that come before the next turn, once it is near; and whether everybody would count them. */
        val roadsBefore: Int = 0,
        val roadsBeforeSure: Boolean = true,
        /** Seconds until there is something to do: the next turn, or lanes to mind before it. */
        val quietS: Double = 0.0,
        /** The turn that has just been made, by the roads it goes from and to; 0: none. */
        val turnMade: Double = 0.0,
        /** What each line of [say] is about, in the same order. */
        val cues: List<Cue> = emptyList(),
        /** From where the driver has to be ready for the next step to the step itself: the length of a slip road's own lane. */
        val readyBeforeM: Double = 0.0,
    ) {
        /** What the driver is shown and told: to where the lane for an exit opens, as on the signs; to the turn itself anywhere else. */
        val toReadyM: Double get() = (toStepM - readyBeforeM).coerceAtLeast(0.0)

        /** The next turn is the 2nd or 3rd to its side from here: 2 or 3; 0 when it is the first, or when that cannot be told for certain. */
        val turnNumber: Int get() = if (roadsBeforeSure && roadsBefore in 1..2) roadsBefore + 1 else 0

        fun showLanes(lost: Boolean) = active && !lost && !turnRound && onRoute && !offRoute && !arrived &&
            toStepM > 0.0 && toStepM <= laneRangeM
    }

    private val coreHandle = core.nativeHandle
    private var handle: Long = nativeCreate(core.nativeHandle, ways.nativeHandle)

    /** Junctions the current route goes straight through that have lanes to mind. Changes with [steps]. */
    var passes: List<Pass> = emptyList()
        private set

    /** The current route's steps. Read again after a start and after [State.rerouted]. */
    var steps: List<Step> = emptyList()
        private set

    /** Returns null when started, else why there is no route. */
    fun start(fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, headingDeg: Double = Double.NaN): String? {
        val error = nativeStart(handle, fromLat, fromLon, toLat, toLon, headingDeg)
        if (error == null) steps = readSteps()
        return error
    }

    /** Adds a stop on the way: returns null when the route through it is planned, else why not. */
    fun addStop(stopLat: Double, stopLon: Double, fromLat: Double, fromLon: Double, headingDeg: Double = Double.NaN): String? {
        val error = nativeAddStop(handle, stopLat, stopLon, fromLat, fromLon, headingDeg)
        if (error == null) steps = readSteps()
        return error
    }

    /** Drops the stop; the next reroute goes straight to the destination. */
    fun clearStop() = nativeClearStop(handle)

    private var speech: List<Any>? = null

    /** How many seconds late the car plays the voice, and whether very sharp bends are said and speed cameras are warned of. */
    fun setSpeech(leadS: Double, sayBends: Boolean, cameras: Boolean = true, /** Only what has to be heard. */ brief: Boolean = false, /** How long the sound before the last call for a turn is, in seconds. */ soundS: Double = 0.0, /** The driver's time to react: above 1 everything comes sooner. */ more: Double = 1.0, /** How fast the voice speaks. */ lettersPerS: Double = 14.0) {
        val now = listOf(leadS, sayBends, cameras, brief, soundS, more, lettersPerS)
        if (now != speech) { speech = now; nativeSetSpeech(handle, leadS, sayBends, cameras, brief, soundS, more, lettersPerS) }
    }

    /** Turns made so often that the call at the turn is enough ([State.turnMade]). */
    fun setKnownTurns(keys: Collection<Double>) = nativeSetKnownTurns(handle, keys.toDoubleArray())

    private var auto = true

    /** Whether a wrong turn brings a new route by itself. */
    fun setAutoReroute(on: Boolean) {
        if (on != auto) { auto = on; nativeSetAutoReroute(handle, on) }
    }

    fun update(e: GpsFilter.Estimate): State {
        val v = nativeUpdate(handle, e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting, e.courseDeg, e.sensedMps, e.sensedSigma)
        val t = nativeTexts(handle)
        val rerouted = v[9] != 0.0
        if (rerouted) steps = readSteps()
        val say = t.drop(3)
        val cues = if (say.isEmpty()) emptyList() else nativeCues(handle).toList().chunked(5) { Cue(it[0].toInt(), it[1].toInt(), it[2], Cue.Alert.entries.getOrElse(it[3].toInt()) { Cue.Alert.None }, it[4] != 0.0) }
        return State(
            cues = cues,
            active = v[0] != 0.0, stepIndex = v[1].toInt(), toStepM = v[2], thenIndex = v[3].toInt(),
            roundaboutExitsPassed = v[4].toInt(), speedLimitMph = v[5].toInt(), remainingM = v[6], remainingS = v[7],
            offRoute = v[8] != 0.0, rerouted = rerouted, arrived = v[10] != 0.0,
            roadName = t[0], roadRef = t[1], roadRefStyle = RefStyle.entries[v[13].toInt()],
            say = say,
            snappedLat = v[11], snappedLon = v[12], alongM = v[15], onRoute = v[16] != 0.0,
            thenGapM = v.getOrElse(17) { 0.0 },
            lowerLimitMph = v[18].toInt(), lowerLimitInM = v[19], sectionMph = v[20], sectionActive = v[21] != 0.0,
            nextCameraM = v.getOrElse(22) { -1.0 }, camerasAhead = v.getOrElse(23) { 0.0 }.toInt(),
            nextSignalM = v.getOrElse(24) { -1.0 }, signalsAhead = v.getOrElse(25) { 0.0 }.toInt(),
            nextHumpM = v.getOrElse(26) { -1.0 }, humpsAhead = v.getOrElse(27) { 0.0 }.toInt(),
            trouble = t.getOrElse(2) { "" }, troubleInM = v[29], troubleDelayS = v[30], roadClosed = v[28].toInt() == ROAD_CLOSED, differences = v[31].toInt(),
            liveDelayS = v[32].takeIf { it >= 0 }, laneRangeM = v[33], passIndex = v[34].toInt(), toPassM = v[35], turnRound = v[36] != 0.0, laneStage = v[37].toInt(),
            bendKind = v[38].toInt(), bendRight = v[39] != 0.0, bendInM = v[40], stopsLeft = v[41].toInt(), toStopM = v[42], toStopS = v[43],
            sectionLeftM = v[44], sectionLimitMph = v[45].toInt(), sectionWhole = v[46] != 0.0, sectionWaiting = v[47] != 0.0,
            wrongWay = v[48] != 0.0, spots = com.drivemate.app.data.RoadSpot.read(v, 56), advisedMph = v[53].toInt(), forkDoubt = v[54] != 0.0, readyBeforeM = (v[2] - v[55]).coerceAtLeast(0.0),
            roadsBefore = v[49].toInt(), roadsBeforeSure = v[50] != 0.0, quietS = v[51], turnMade = v[52],
        )
    }

    /** Starts on a route the driver picked in the preview. [avoid]: 1 motorways, 2 tolls, 4 ferries (for reroutes too). */
    fun startWith(plan: Planner, index: Int, avoid: Int) {
        nativeStartWith(handle, plan.handle, index, avoid)
        steps = readSteps()
    }

    /** The current route's points as lat, lon, lat, lon, ... Read again after a start and after a reroute. */
    fun routePoints(): DoubleArray = nativeRoutePoints(handle)

    /** Live trouble on the current route, from [com.drivemate.app.online.TrafficLayer.layIncidents]. A new route drops it. */
    fun setIncidents(laid: DoubleArray) = nativeSetIncidents(handle, laid)

    /**
     * Live traffic on the current route from [alongM] on: each delay is put where it is, and counts down as the car
     * gets through it. Null: not known (any more). A new route drops it.
     */
    fun setDelays(t: com.drivemate.app.online.TrafficResult?, alongM: Double) =
        if (t == null) nativeSetDelays(handle, DoubleArray(0), IntArray(0), IntArray(0), DoubleArray(0), -1.0, 0.0)
        else nativeSetDelays(handle, t.points, t.starts, t.ends, t.delays, t.delayS, alongM)

    /** An online service's limits and lanes for the current route, shown in place of the map's. Then read [steps] again. */
    fun setProvider(facts: com.drivemate.app.online.TrafficLayer.LaidFacts) {
        nativeSetProvider(handle, facts.limits, facts.laneAt, facts.lanes.toTypedArray())
        if (facts.asked != 0) nativeCompareRoads(handle, facts.roadAt, facts.roads.toTypedArray(), facts.asked)
        steps = readSteps()
    }

    /** Reroutes from now on go round the live trouble known now ([com.drivemate.app.online.TrafficLayer.setLive]). */
    fun useLive() = nativeUseLive(handle)

    /** Plans again from the car, round the live trouble. False when it could not; the old route then stays. */
    fun replan(lat: Double, lon: Double, headingDeg: Double): Boolean =
        nativeReplan(handle, lat, lon, headingDeg).also { if (it) steps = readSteps() }

    /** The stop still to come (lat, lon), or null. */
    fun stop(): DoubleArray? = nativeStop(handle).takeIf { it.size >= 2 }?.copyOf(2)

    /** All of them still to come: lat, lon, ... */
    fun stops(): DoubleArray = nativeStop(handle)

    /** All the stops still to be made: lat, lon, ... Null when there is a way through them, else why not (the old ones stay). */
    /** What can be seen near the turns ([com.drivemate.app.data.Landmark.near]), for this route: spoken where it helps. */
    fun setLandmarks(at: DoubleArray) = nativeSetLandmarks(handle, at, com.drivemate.app.data.Landmark.spoken.toTypedArray())

    fun setStops(stops: DoubleArray, fromLat: Double, fromLon: Double, headingDeg: Double = Double.NaN): String? {
        val error = nativeSetStops(handle, stops, fromLat, fromLon, headingDeg)
        if (error == null) steps = readSteps()
        return error
    }

    /** One that is still to come, and where on the route. */
    data class Ahead(val fromM: Double, val toM: Double, val what: Difference)

    fun differencesAhead(): List<Ahead> = nativeDifferencesAhead(handle).map { l -> l.split('\t', limit = 3).let { Ahead(it[0].toDouble(), it[1].toDouble(), readDifference(it[2])) } }

    fun differences(): List<Difference> = nativeDifferences(handle).map(::readDifference)

    private fun readDifference(line: String): Difference {
        val f = line.split('\t')
        return Difference(f[0] == "1", f[1].toInt(), f[2], f[3].toLong(), f[4] == "1", f[5].toDouble(), f[6].toInt(), f[7], f[8], f.getOrNull(9)?.toIntOrNull() ?: 0, f.getOrNull(10).orEmpty(),
            when (f[0]) { "2" -> "toll"; "3" -> "unpaved"; "4" -> "number"; else -> "" }, f.getOrNull(11).orEmpty(), f.getOrNull(12).orEmpty())
    }

    /** The limits on the rest of this route that the vehicle is over and that are not only for through traffic. */
    fun limitsOver(at: java.time.LocalDateTime = java.time.LocalDateTime.now()): List<com.drivemate.app.data.RouteLimit> =
        RoadRules.limits(nativeRules(handle, RoadRules.minute(at), RoadRules.day(at))).filter { !it.endsThere }

    /** What the rest of this route costs in zones and at tolls, and where each begins. */
    fun charges(at: java.time.LocalDateTime = java.time.LocalDateTime.now()): List<com.drivemate.app.data.RouteCharge> =
        RoadRules.charges(nativeRules(handle, RoadRules.minute(at), RoadRules.day(at)))

    /** The driver says what the limit is on the road the car is on (0: none known). In use at once; the stretch, with what was shown before. */
    fun correctLimit(mph: Int): Difference? = nativeCorrectLimit(handle, mph)?.let(::readDifference)

    /** What the arrival time allows for, from the next [update] on. */
    fun setConditions(c: TripConditions) = nativeSetConditions(handle, c.busyness, c.pace, c.minute)

    /** Cameras, lights, bumps and the destination on the route: map marker kind and metres along it, in pairs. */
    fun routeMarkers(): DoubleArray = nativeRouteMarkers(handle)

    /** Something still to come on the drive: speed cameras, or (with live traffic) a queue and the minutes it costs. Places are 0, the start, to 1, the destination. */
    data class RailMark(val camera: Boolean, /** Where its picture goes, clear of the others. */ val at: Double, /** Where it really is, and ends. */ val from: Double, val to: Double, val minutes: Int, val count: Int)

    /** The whole drive on one line, the car at [car]. */
    data class Rail(val car: Double, val marks: List<RailMark>)

    /** From the last [update]. [gap]: how far apart two pictures must be, as a share of the line. */
    fun rail(gap: Double): Rail = nativeRail(handle, gap).let { v ->
        Rail(v[0], (1 until v.size step 6).map { i -> RailMark(v[i] == 1.0, v[i + 1], v[i + 2], v[i + 3], v[i + 4].toInt(), v[i + 5].toInt()) })
    }

    /** The lanes to draw on the road before its junctions, for [com.drivemate.app.map.MapFeed.setRoute]. */
    fun routeLanes(): ByteArray = nativeRouteLanes(handle)

    // Two fields from the engine: the arrows, and "0", "1through" (will do) or "2through" (best) for each lane.
    private fun readLanes(arrows: String, use: String): Lanes {
        if (arrows.isEmpty()) return Lanes(emptyList(), emptyList())
        val u = use.removePrefix("u").split('|')
        return Lanes(arrows.split('|'), u.map { it != "0" }, u.map { it.drop(1) }, u.map { it.startsWith("2") }, use.startsWith("u"))
    }

    private fun readStages(text: String): List<Lanes> =
        if (text.isEmpty()) emptyList() else text.split('#').map { s -> readLanes(s.substringBefore('~'), s.substringAfter('~')) }

    private fun readSteps(): List<Step> {
        passes = nativePasses(handle).map { line -> line.split('\t').let { Pass(it[0], readLanes(it[1], it[2]), readStages(it.getOrElse(3) { "" }), it.getOrNull(4)?.toIntOrNull() ?: 0) } }
        return nativeSteps(handle).map(::readStep)
    }

    private fun readStep(line: String): Step {
        val f = line.split('\t')
        val lanes = readLanes(f[7], f[8])
        return Step(
            type = Maneuver.entries[f[0].toInt()], roundaboutExit = f[1].toInt(), road = f[2], ref = f[3],
            refStyle = RefStyle.entries[f[4].toInt()], towards = f[5], text = f[6], laneArrows = lanes.arrows,
            laneUse = lanes.use, laneFollow = lanes.follow, laneBest = lanes.best, lanesUsual = lanes.usual, turnDeg = f[9].toDouble(), atM = f[10].toDouble(),
            branches = f.getOrElse(15) { "" }.split(',').mapNotNull { it.toDoubleOrNull() },
            junction = f.getOrElse(11) { "" },
            ringArmsDeg = f.getOrElse(12) { "" }.split(',').mapNotNull { it.toDoubleOrNull() },
            ringExitDeg = f.getOrElse(13) { "-1" }.toDoubleOrNull() ?: -1.0,
            leaveAtM = f.getOrElse(14) { "0" }.toDoubleOrNull() ?: 0.0,
            stages = readStages(f.getOrElse(16) { "" }),
            ringPlan = f.getOrElse(17) { "" }.split(',').mapNotNull { it.toIntOrNull() }.takeIf { it.size == 4 }?.let { RingPlan(it[0], it[1], it[2], it[3]) },
        )
    }

    override fun close() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    companion object {
        private const val ROAD_CLOSED = 1 // the engine's IncidentKind::Closed

        /**
         * A turn drawn as it is on the road: a gentle turn is a gentle arrow. Kept within what its words say, so "turn
         * right" never looks like straight on and "keep left" never like a turn.
         */
        fun arrowDeg(type: Maneuver, turnDeg: Double): Double {
            val a = kotlin.math.abs(turnDeg)
            return when (type) {
                Maneuver.Left -> -a.coerceIn(45.0, 130.0)
                Maneuver.Right -> a.coerceIn(45.0, 130.0)
                Maneuver.SlightLeft -> -a.coerceIn(25.0, 50.0)
                Maneuver.SlightRight -> a.coerceIn(25.0, 50.0)
                Maneuver.KeepLeft, Maneuver.ExitLeft -> -a.coerceIn(14.0, 40.0)
                Maneuver.KeepRight, Maneuver.ExitRight -> a.coerceIn(14.0, 40.0)
                Maneuver.SharpLeft -> -a.coerceIn(125.0, 140.0)
                Maneuver.SharpRight -> a.coerceIn(125.0, 140.0)
                else -> 0.0
            }
        }

        /** The region map packs that hold motorway junction numbers (replaces the list). */
        fun setMapFiles(paths: List<String>) = nativeSetMapFiles(paths.toTypedArray())

        /** The UK's speed cameras, average-speed zones and two-way roads' turn lanes ([roadsideText]); returns how many cameras. Used by drives started after it. */
        fun setRoadside(text: ByteArray): Int = nativeSetRoadside(text)

        /** The roadside files, one after the other: from [newer] (they match its roads) where it has them, else the app's. */
        fun roadsideText(assets: android.content.res.AssetManager, newer: java.io.File? = null, spots: Boolean = true): ByteArray =
            // The app's own lane links first: newer ones come at the end of the map's uk-lanes.tsv and take their place.
            (listOf("uk-lane-links.tsv", "uk-cameras.tsv", "uk-lanes.tsv", CHECKED, "uk-lanes-reviewed.tsv") + if (spots) listOf(SPOTS) else emptyList()).map { name ->
                val file = newer?.let { java.io.File(it, name) }?.takeIf { it.exists() }
                val own by lazy { runCatching { assets.open("roadside/$name").use { it.readBytes() } }.getOrDefault(ByteArray(0)) }
                val theirs = file?.readBytes()
                // Lanes from photos: whichever was changed last, as the app may be newer than the map.
                (if (theirs == null || (name == CHECKED && edition(own) > edition(theirs))) own else theirs) + '\n'.code.toByte()
            }.reduce { a, b -> a + b }

        private const val SPOTS = "uk-spots.tsv"
        private const val CHECKED = "uk-lanes-checked.tsv"

        /** "# edition 2" in its first lines; 0 without one. */
        internal fun edition(text: ByteArray): Int =
            Regex("^# edition (\\d+)", RegexOption.MULTILINE).find(String(text, 0, minOf(text.size, 600)))?.groupValues?.get(1)?.toIntOrNull() ?: 0

        /**
         * The same, but the largest of the files is read just once: from then on [kept], made from it, is used where it lies on the phone.
         * [app]: changes with every install, for the files that come with the app.
         */
        fun setRoadside(assets: android.content.res.AssetManager, newer: java.io.File?, kept: java.io.File, app: Long): Int {
            val from = newer?.let { java.io.File(it, SPOTS) }?.takeIf { it.exists() }
            val stamp = if (from != null) from.lastModified() * 31 + from.length() else app
            val cameras = nativeSetRoadsideKept(roadsideText(assets, newer, spots = false), kept.absolutePath, stamp, false)
            return if (cameras >= 0) cameras else nativeSetRoadsideKept(roadsideText(assets, newer), kept.absolutePath, stamp, true)
        }

        /** What the driver has said about roads ([com.drivemate.app.data.RoadReviews.answers]), for drives started after it. */
        fun setAnswers(lines: List<String>) {
            Engine.version // loads the native library
            nativeSetAnswers(lines.toTypedArray())
        }

        @JvmStatic private external fun nativeSetAnswers(lines: Array<String>)
        @JvmStatic private external fun nativeSetMapFiles(paths: Array<String>)
        @JvmStatic private external fun nativeSetRoadside(text: ByteArray): Int
        @JvmStatic private external fun nativeSetRoadsideKept(text: ByteArray, path: String, stamp: Long, make: Boolean): Int
    }

    fun setSection(lat: Double, lon: Double, endLat: Double, endLon: Double) =
        nativeSection(handle, lat, lon, endLat, endLon)

    private external fun nativeSection(h: Long, lat: Double, lon: Double, endLat: Double, endLon: Double)
    private external fun nativeCreate(core: Long, ways: Long): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeStart(handle: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, heading: Double): String?
    private external fun nativeUpdate(
        handle: Long, t: Double, lat: Double, lon: Double, speed: Double, heading: Double, acc: Double, coasting: Boolean, course: Double,
        sensed: Double, sensedSigma: Double,
    ): DoubleArray
    private external fun nativeTexts(handle: Long): Array<String>
    private external fun nativeSteps(handle: Long): Array<String>
    private external fun nativePasses(handle: Long): Array<String>
    private external fun nativeRoutePoints(handle: Long): DoubleArray
    private external fun nativeSetConditions(handle: Long, busyness: Double, pace: Double, minute: Double)
    private external fun nativeUseLive(handle: Long)
    private external fun nativeReplan(handle: Long, lat: Double, lon: Double, heading: Double): Boolean
    private external fun nativeStop(handle: Long): DoubleArray
    private external fun nativeSetLandmarks(handle: Long, at: DoubleArray, words: Array<String>)
    private external fun nativeSetStops(handle: Long, stops: DoubleArray, fromLat: Double, fromLon: Double, heading: Double): String?
    private external fun nativeSetProvider(handle: Long, limits: DoubleArray, laneAt: DoubleArray, lanes: Array<String>)
    private external fun nativeRules(handle: Long, minute: Int, day: Int): Array<String>
    private external fun nativeCorrectLimit(handle: Long, mph: Int): String?
    private external fun nativeDifferences(handle: Long): Array<String>
    private external fun nativeDifferencesAhead(handle: Long): Array<String>
    private external fun nativeCompareRoads(handle: Long, at: DoubleArray, texts: Array<String>, asked: Int)
    private external fun nativeSetIncidents(handle: Long, laid: DoubleArray)
    private external fun nativeSetDelays(handle: Long, theirs: DoubleArray, starts: IntArray, ends: IntArray, delays: DoubleArray, total: Double, along: Double)
    private external fun nativeRouteMarkers(handle: Long): DoubleArray
    private external fun nativeRouteLanes(handle: Long): ByteArray
    private external fun nativeRail(handle: Long, gap: Double): DoubleArray
    private external fun nativeStartWith(handle: Long, plan: Long, index: Int, avoid: Int)
    private external fun nativeAddStop(handle: Long, stopLat: Double, stopLon: Double, fromLat: Double, fromLon: Double, heading: Double): String?
    private external fun nativeClearStop(handle: Long)
    private external fun nativeSetSpeech(handle: Long, leadS: Double, sayBends: Boolean, cameras: Boolean, brief: Boolean, soundS: Double, more: Double, lettersPerS: Double)
    private external fun nativeSetKnownTurns(handle: Long, keys: DoubleArray)
    private external fun nativeSetAutoReroute(handle: Long, on: Boolean)
    private external fun nativeCues(handle: Long): DoubleArray
}
