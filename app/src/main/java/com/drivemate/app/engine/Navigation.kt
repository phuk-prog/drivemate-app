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
    )

    /** Somewhere on this drive where our map and the online service disagree. Only what our map says is kept. */
    data class Difference(
        val lanes: Boolean, val rank: Int, val road: String, val way: Long, val oneWay: Boolean, val headingDeg: Double,
        /** Our map's limit (0: none), or its lanes ("left|through", "": none). */
        val mapMph: Int, val mapLanes: String,
        /** The road, as driven: "lat,lon;lat,lon;...". */
        val points: String,
    )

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
        val lowerLimitInM: Double = 0.0,
        val sectionMph: Double = 0.0,
        val sectionActive: Boolean = false,
        /** The nearest speed camera ahead (metres), or -1; and how many are ahead within 2 km. */
        val nextCameraM: Double = -1.0,
        val camerasAhead: Int = 0,
        /** The nearest traffic lights ahead (metres, within 1 km), or -1; and how many are ahead. */
        val nextSignalM: Double = -1.0,
        val signalsAhead: Int = 0,
        /** The nearest speed hump or bump ahead (metres, within 500 m), or -1; and how many are ahead. */
        val nextHumpM: Double = -1.0,
        val humpsAhead: Int = 0,
        /** Live trouble ahead on the route (online): "Queue: crash", or "" for none; how far to it, and the delay. */
        val trouble: String = "",
        val troubleInM: Double = -1.0,
        val troubleDelayS: Double = 0.0,
        val roadClosed: Boolean = false,
        /** How many [differences] there are so far. */
        val differences: Int = 0,
        /** Live delay still ahead on the route (seconds), or null when it is not known. Not in [remainingS]. */
        val liveDelayS: Double? = null,
    ) {
        val laneRangeM: Double get() = when {
            roadRefStyle == RefStyle.Motorway -> 1609.344
            speedLimitMph >= 50 -> 804.672
            else -> 274.32
        }
        fun showLanes(lost: Boolean) = active && !lost && onRoute && !offRoute && !arrived &&
            toStepM > 0.0 && toStepM <= laneRangeM
    }

    private var handle: Long = nativeCreate(core.nativeHandle, ways.nativeHandle)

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

    fun update(e: GpsFilter.Estimate): State {
        val v = nativeUpdate(handle, e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting, e.courseDeg)
        val t = nativeTexts(handle)
        val rerouted = v[9] != 0.0
        if (rerouted) steps = readSteps()
        return State(
            active = v[0] != 0.0, stepIndex = v[1].toInt(), toStepM = v[2], thenIndex = v[3].toInt(),
            roundaboutExitsPassed = v[4].toInt(), speedLimitMph = v[5].toInt(), remainingM = v[6], remainingS = v[7],
            offRoute = v[8] != 0.0, rerouted = rerouted, arrived = v[10] != 0.0,
            roadName = t[0], roadRef = t[1], roadRefStyle = RefStyle.entries[v[13].toInt()],
            say = t.drop(3),
            snappedLat = v[11], snappedLon = v[12], alongM = v[15], onRoute = v[16] != 0.0,
            thenGapM = v.getOrElse(17) { 0.0 },
            lowerLimitMph = v[18].toInt(), lowerLimitInM = v[19], sectionMph = v[20], sectionActive = v[21] != 0.0,
            nextCameraM = v.getOrElse(22) { -1.0 }, camerasAhead = v.getOrElse(23) { 0.0 }.toInt(),
            nextSignalM = v.getOrElse(24) { -1.0 }, signalsAhead = v.getOrElse(25) { 0.0 }.toInt(),
            nextHumpM = v.getOrElse(26) { -1.0 }, humpsAhead = v.getOrElse(27) { 0.0 }.toInt(),
            trouble = t.getOrElse(2) { "" }, troubleInM = v[29], troubleDelayS = v[30], roadClosed = v[28].toInt() == ROAD_CLOSED, differences = v[31].toInt(),
            liveDelayS = v[32].takeIf { it >= 0 },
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
        steps = readSteps()
    }

    /** Reroutes from now on go round the live trouble known now ([com.drivemate.app.online.TrafficLayer.setLive]). */
    fun useLive() = nativeUseLive(handle)

    /** Plans again from the car, round the live trouble. False when it could not; the old route then stays. */
    fun replan(lat: Double, lon: Double, headingDeg: Double): Boolean =
        nativeReplan(handle, lat, lon, headingDeg).also { if (it) steps = readSteps() }

    /** The stop still to come (lat, lon), or null. */
    fun stop(): DoubleArray? = nativeStop(handle).takeIf { it.size == 2 }

    fun differences(): List<Difference> = nativeDifferences(handle).map { line ->
        val f = line.split('\t')
        Difference(f[0] == "1", f[1].toInt(), f[2], f[3].toLong(), f[4] == "1", f[5].toDouble(), f[6].toInt(), f[7], f[8])
    }

    /** What the arrival time allows for, from the next [update] on. */
    fun setConditions(c: TripConditions) = nativeSetConditions(handle, c.busyness, c.pace)

    /** Cameras, lights, bumps and the destination on the route: map marker kind and metres along it, in pairs. */
    fun routeMarkers(): DoubleArray = nativeRouteMarkers(handle)

    private fun readSteps(): List<Step> = nativeSteps(handle).map { line ->
        val f = line.split('\t')
        val arrows = if (f[7].isEmpty()) emptyList() else f[7].split('|')
        val use = if (f[8].isEmpty()) emptyList() else f[8].split('|').map { it == "1" }
        Step(
            type = Maneuver.entries[f[0].toInt()], roundaboutExit = f[1].toInt(), road = f[2], ref = f[3],
            refStyle = RefStyle.entries[f[4].toInt()], towards = f[5], text = f[6], laneArrows = arrows,
            laneUse = use, turnDeg = f[9].toDouble(), atM = f[10].toDouble(),
            branches = f.getOrElse(15) { "" }.split(',').mapNotNull { it.toDoubleOrNull() },
            junction = f.getOrElse(11) { "" },
            ringArmsDeg = f.getOrElse(12) { "" }.split(',').mapNotNull { it.toDoubleOrNull() },
            ringExitDeg = f.getOrElse(13) { "-1" }.toDoubleOrNull() ?: -1.0,
            leaveAtM = f.getOrElse(14) { "0" }.toDoubleOrNull() ?: 0.0,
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

        /** The region map packs that hold motorway junction numbers (replaces the list). */
        fun setMapFiles(paths: List<String>) = nativeSetMapFiles(paths.toTypedArray())

        /** The UK's speed cameras, average-speed zones and two-way roads' turn lanes ([roadsideText]); returns how many cameras. Used by drives started after it. */
        fun setRoadside(text: ByteArray): Int = nativeSetRoadside(text)

        /** The roadside files, one after the other: from [newer] (they match its roads) where it has them, else the app's. */
        fun roadsideText(assets: android.content.res.AssetManager, newer: java.io.File? = null): ByteArray =
            listOf("uk-cameras.tsv", "uk-lanes.tsv", "uk-lanes-checked.tsv").map { name ->
                val file = newer?.let { java.io.File(it, name) }?.takeIf { it.exists() }
                (file?.readBytes() ?: assets.open("roadside/$name").use { it.readBytes() }) + '\n'.code.toByte()
            }.reduce { a, b -> a + b }

        /** What the driver has said about roads ([com.drivemate.app.data.RoadReviews.answers]), for drives started after it. */
        fun setAnswers(lines: List<String>) {
            Engine.version // loads the native library
            nativeSetAnswers(lines.toTypedArray())
        }

        @JvmStatic private external fun nativeSetAnswers(lines: Array<String>)
        @JvmStatic private external fun nativeSetMapFiles(paths: Array<String>)
        @JvmStatic private external fun nativeSetRoadside(text: ByteArray): Int
    }

    fun setSection(lat: Double, lon: Double, endLat: Double, endLon: Double) =
        nativeSection(handle, lat, lon, endLat, endLon)

    private external fun nativeSection(h: Long, lat: Double, lon: Double, endLat: Double, endLon: Double)
    private external fun nativeCreate(core: Long, ways: Long): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeStart(handle: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, heading: Double): String?
    private external fun nativeUpdate(
        handle: Long, t: Double, lat: Double, lon: Double, speed: Double, heading: Double, acc: Double, coasting: Boolean, course: Double,
    ): DoubleArray
    private external fun nativeTexts(handle: Long): Array<String>
    private external fun nativeSteps(handle: Long): Array<String>
    private external fun nativeRoutePoints(handle: Long): DoubleArray
    private external fun nativeSetConditions(handle: Long, busyness: Double, pace: Double)
    private external fun nativeUseLive(handle: Long)
    private external fun nativeReplan(handle: Long, lat: Double, lon: Double, heading: Double): Boolean
    private external fun nativeStop(handle: Long): DoubleArray
    private external fun nativeSetProvider(handle: Long, limits: DoubleArray, laneAt: DoubleArray, lanes: Array<String>)
    private external fun nativeDifferences(handle: Long): Array<String>
    private external fun nativeSetIncidents(handle: Long, laid: DoubleArray)
    private external fun nativeSetDelays(handle: Long, theirs: DoubleArray, starts: IntArray, ends: IntArray, delays: DoubleArray, total: Double, along: Double)
    private external fun nativeRouteMarkers(handle: Long): DoubleArray
    private external fun nativeStartWith(handle: Long, plan: Long, index: Int, avoid: Int)
    private external fun nativeAddStop(handle: Long, stopLat: Double, stopLon: Double, fromLat: Double, fromLon: Double, heading: Double): String?
    private external fun nativeClearStop(handle: Long)
}
