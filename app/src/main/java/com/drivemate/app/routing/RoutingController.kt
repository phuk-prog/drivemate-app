package com.drivemate.app.routing

import android.content.Context
import com.drivemate.app.data.AVOID_ONLY
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Search
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.search.SearchData
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

/**
 * The offline data (routing core + search file), search, the route preview
 * and starting a drive. Everything here runs without the internet once the
 * data is on the phone.
 */
class RoutingController(
    context: Context,
    private val scope: CoroutineScope,
    private val online: com.drivemate.app.online.Online,
    /** The driver's own pace, learned from their drives, and where a finished drive's result goes. */
    private val pace: () -> Double = { 1.0 },
    private val onLearned: (Double) -> Unit = {},
    private val onArrived: (com.drivemate.app.data.ArrivalLog.Drive) -> Unit = {},
) {
    /** What was chosen in the preview for this trip alone; null: it goes by Settings. */
    val trip = MutableStateFlow<com.drivemate.app.data.TripOptions?>(null)

    private fun conditions() = com.drivemate.app.engine.TripConditions.now(pace())

    /** Where exactly to go at a place that is large, and what that is. */
    data class WayIn(val kind: Kind, val lat: Double, val lon: Double, /** Of a car park: its name, whether it is to be paid (0 not known, 1 free, 2 paid) and how far it is from there to the place. */ val note: String = "",
        /** On the edge of the car park, where the map shows it; NaN: none. */ val gateLat: Double = Double.NaN, val gateLon: Double = Double.NaN) {
        enum class Kind(val label: String) { Main("Main entrance"), Cars("Car park entrance"), Near("Car park near by"), Public("Another door"), LastTime("Where you stopped last time"), Middle("Middle of the place") }
    }

    /** The route preview: up to three routes to [to], one [selected]. */
    data class Preview(
        val to: SavedPlace,
        val plan: Planner? = null,
        val selected: Int = 0,
        val error: String? = null,
        val planning: Boolean = true,
        /** Live traffic per route option (online, with a TomTom key). */
        val traffic: Map<Int, com.drivemate.app.online.TrafficResult> = emptyMap(),
        /** The driver has picked one: leave it picked. */
        val picked: Boolean = false,
        /** Weather to know about on the way that is picked; null: not known. */
        val weather: List<com.drivemate.app.online.Weather.Warning>? = null,
        /** Stops on the way, in order; then there is one route, through them all. */
        val stops: List<SavedPlace> = emptyList(),
        /** The limits for this vehicle could be looked up. False for one with limits means that the routes do not keep to them. */
        val rulesReady: Boolean = true,
        /** Where it was planned from: latitude, longitude, heading (or NaN). */
        val from: DoubleArray = DoubleArray(0),
        /** Where one can go in, the middle of it among them, and which it is now; none when nothing is known. */
        val waysIn: List<WayIn> = emptyList(), val wayIn: Int = 0,
    ) {
        /** Where the routes really go. */
        val aim: SavedPlace get() = waysIn.getOrNull(wayIn)?.let { to.copy(lat = it.lat, lon = it.lon) } ?: to

        /** What the map shows before the first road and after the last, for the route that is picked. */
        val ends: com.drivemate.app.map.Ends by lazy {
            val o = plan?.options?.getOrNull(selected)
            // The ways into the car park that is driven to; of the others only once one of them is picked.
            val gates = waysIn.filter { it.gateLat.isFinite() && it.kind == (waysIn.getOrNull(wayIn)?.kind ?: WayIn.Kind.Cars) }.flatMap { listOf(it.gateLat, it.gateLon) }.toDoubleArray()
            if (o == null) com.drivemate.app.map.Ends.NONE else com.drivemate.app.map.Ends.of(o.points, from, doubleArrayOf(to.lat, to.lon), gates)
        }
    }

    /** Where the driver left the car the last time there; null: not known. Set by the app. */
    var lastStop: (SavedPlace) -> com.drivemate.app.data.StoppedAt? = { null }

    /**
     * The way into its own car park first, else the main door, else the middle. The driver's own last time is offered and not taken: it may have
     * been a street round the corner. So are public car parks a short walk away. A house beside a shop has no car park of its own, so for
     * what looks like an address it is only offered.
     */
    private fun waysIn(to: SavedPlace, fromLat: Double, fromLon: Double): List<WayIn> {
        val parks = runCatching { com.drivemate.app.engine.CarParks.near(openRouting().first, to.lat, to.lon, fromLat, fromLon) }.getOrDefault(emptyList())
        val house = looksLikeHome(to.name)
        fun ways(own: Boolean) = parks.filter { (it.own && !house) == own }.take(if (own) 1 else 2).flatMap { p ->
            val words = listOf(p.name, when (p.fee) { 1 -> "free"; 2 -> "you pay there"; else -> "" }, if (own || p.offM < 60) "" else "${maxOf(1, Math.round(p.offM * 1.3 / 80))} min walk").filter { it.isNotBlank() }.joinToString(" · ")
            p.gates.take(if (own) 3 else 1).map { WayIn(if (own) WayIn.Kind.Cars else WayIn.Kind.Near, it.toLat, it.toLon, words + if (it.sure) "" else (if (words.isBlank()) "" else " · ") + "the nearest road to it", it.lat, it.lon) }
        }
        val own = ways(true)
        val near = ways(false)
        val doors = runCatching { com.drivemate.app.engine.Doors.of(to.name, to.lat, to.lon) }.getOrDefault(emptyList()).map { d ->
            WayIn(when (d.kind) { com.drivemate.app.engine.Doors.Kind.Main -> WayIn.Kind.Main; com.drivemate.app.engine.Doors.Kind.Cars -> WayIn.Kind.Cars; else -> WayIn.Kind.Public }, d.lat, d.lon)
        }
        val last = lastStop(to)?.let { WayIn(WayIn.Kind.LastTime, it.lat, it.lon) }
        if (doors.isEmpty() && last == null && own.isEmpty() && near.isEmpty()) return emptyList()
        // Any other door is no better than the middle to go to by itself.
        val (good, other) = doors.partition { it.kind != WayIn.Kind.Public }
        // The map's own entrance to a car park is the same as one found by its roads.
        val main = good.filter { g -> own.isEmpty() || g.kind != WayIn.Kind.Cars }
        return own + main + WayIn(WayIn.Kind.Middle, to.lat, to.lon) + near + listOfNotNull(last) + other
    }

    /** A house, a street, a postcode or one of the driver's own places, as against a shop or a station. */
    internal fun looksLikeHome(name: String): Boolean = name.trim().let { n ->
        n.isEmpty() || n.first().isDigit() || HOME.matches(n)
    }

    /** Crashes, closures and queues on the trip's roads. */
    val trouble = com.drivemate.app.online.LiveTrouble(android.os.SystemClock::elapsedRealtime) { b -> online.incidents(b.south, b.west, b.north, b.east) }

    /** Fetches the trouble on [route] and has plans and reroutes go round it. Null when there was no answer. Call off the main thread. */
    fun learnTrouble(route: DoubleArray, whole: Boolean): List<com.drivemate.app.online.OnlineIncident>? {
        val list = trouble.refresh(route, whole)?.let { com.drivemate.app.online.Tfl.onRoute(it, route) }
        // With no signal the last news still counts, until it is old.
        goRound((list ?: trouble.current()).filter { it.points.size >= 4 })
        return list
    }

    /** The stops of [d] in the quickest order, with what that saves in seconds; null when the order is as good as it gets. */
    suspend fun bestOrder(d: DriveController): Pair<List<SavedPlace>, Double>? {
        val e = d.place ?: return null
        val u = d.ui.value
        val o = withContext(Dispatchers.Default) {
            runCatching {
                com.drivemate.app.engine.Planner.bestOrder(openRouting().first, e.lat, e.lon, u.stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), u.toLat, u.toLon, d.avoid)
            }.getOrNull()
        } ?: return null
        return if (o.wasS - o.nowS < 30) null else o.order.map { u.stops[it] } to o.wasS - o.nowS
    }

    /** Whether the driver wants the weather on the way. Set by the app. */
    var wantsWeather: () -> Boolean = { false }

    /** "After the petrol station, turn left", rather than by distance alone. */
    var wantsLandmarks: () -> Boolean = { true }

    /** The weather for the rest of a route from [fromM] on, with place names; null when it is not wanted or not to be had. */
    suspend fun weather(route: DoubleArray, fromM: Double, seconds: Double): List<com.drivemate.app.online.Weather.Warning>? {
        if (!wantsWeather()) return null
        return withContext(Dispatchers.IO) {
            val stops = com.drivemate.app.online.Weather.stops(route, fromM, seconds, System.currentTimeMillis() / 1000)
            com.drivemate.app.online.Weather.ask(stops, vehicle().kind)?.map { it.copy(near = placeName(it.lat, it.lon)) }
        }
    }

    /** What is driven. Set by the app. */
    var vehicle: () -> com.drivemate.app.data.Vehicle = { com.drivemate.app.data.Vehicle() }

    /** Limits, bans and zones for the vehicle, about here and now. Call off the main thread, before planning. */
    internal fun useRules(lat: Double, lon: Double): Boolean =
        runCatching { com.drivemate.app.engine.RoadRules.use(openRouting().first, core.coreFile.parentFile!!, vehicle(), lat, lon) }.getOrDefault(false)

    private fun List<SavedPlace>.places() = flatMap { listOf(it.lat, it.lon) }.toDoubleArray()

    /** The stops of the preview in the quickest order between where it starts and where it ends; null when they are in it already. */
    suspend fun bestOrder(p: Preview): List<SavedPlace>? = withContext(Dispatchers.Default) {
        if (p.stops.size < 2 || p.from.size < 2) return@withContext null
        val o = runCatching { Planner.bestOrder(openRouting().first, p.from[0], p.from[1], p.stops.places(), p.aim.lat, p.aim.lon, avoidNow()) }.getOrNull() ?: return@withContext null
        if (o.wasS - o.nowS < 30) null else o.order.map { p.stops[it] }
    }

    /** What the driver wants to keep off. Set by the app. */
    var avoidNow: () -> Int = { 0 }

    /** Where to charge between the preview's ends, by the driver's own figures; null when it cannot be worked out. Seconds, for a long way. */
    suspend fun chargePlan(p: Preview, ev: com.drivemate.app.data.EvRange): com.drivemate.app.engine.Charging.Plan? = withContext(Dispatchers.Default) {
        if (p.from.size < 2) return@withContext null
        runCatching { com.drivemate.app.engine.Charging.plan(openRouting().first, p.from[0], p.from[1], p.aim.lat, p.aim.lon, p.from.getOrElse(2) { Double.NaN }, avoidNow(), ev) }.getOrNull()
    }

    /**
     * When to set off to be there at [arrive], by the usual traffic of that time. Worked out twice: how long it takes depends on when it
     * starts. With no live traffic in it, as nobody knows that in advance. Null when there is no way or no time left.
     */
    suspend fun leaveBy(p: Preview, arrive: java.time.LocalDateTime): java.time.LocalDateTime? = withContext(Dispatchers.Default) {
        if (p.from.size < 2) return@withContext null
        runCatching {
            val (c, w) = openRouting()
            var leave = arrive.minusSeconds((p.plan?.options?.getOrNull(p.selected)?.seconds ?: 3600.0).toLong())
            repeat(2) {
                val s = Planner.plan(c, w, p.from[0], p.from[1], p.aim.lat, p.aim.lon, Double.NaN, avoidNow(), com.drivemate.app.engine.TripConditions.now(pace(), leave), p.stops.places()).use { it.options.first().seconds }
                leave = arrive.minusSeconds(s.toLong())
            }
            leave.takeIf { it.isAfter(java.time.LocalDateTime.now()) }
        }.getOrNull()
    }

    /** How long it takes when setting off at [leave], in seconds, by the usual traffic of that time; null when there is no way. */
    suspend fun secondsAt(p: Preview, leave: java.time.LocalDateTime): Double? = withContext(Dispatchers.Default) {
        if (p.from.size < 2) return@withContext null
        runCatching {
            val (c, w) = openRouting()
            Planner.plan(c, w, p.from[0], p.from[1], p.aim.lat, p.aim.lon, Double.NaN, avoidNow(), com.drivemate.app.engine.TripConditions.now(pace(), leave), p.stops.places()).use { it.options.first().seconds }
        }.getOrNull()
    }

    /** A place on the way with what stopping there really costs: the drive through it against the drive without it, by our own router. */
    data class OnTheWay(val place: Search.Result, /** Along the way from here. */ val aheadM: Double, val extraS: Double, val extraM: Double)

    /**
     * Places of [kinds] along [route] from [fromM] on, the nearest first. First those close to the road, then for the likeliest
     * the real way there and on: one on the other carriageway of a motorway costs the drive to the next junction and back, and is told so
     * or left out. Both ways of each pair are worked out from the same place at the same moment. Off the main thread.
     */
    suspend fun onTheWay(kinds: List<String>, route: DoubleArray, fromM: Double, from: DoubleArray, to: DoubleArray, stops: DoubleArray, avoid: Int, most: Int = 6,
        /** What it costs at a place, when that matters: then the cheap ones further on are looked at as well as the nearest. */
        price: ((Double, Double) -> Double?)? = null): List<OnTheWay> = withContext(Dispatchers.Default) {
        val services = "Services" in kinds
        val close = Corridor.along(route, fromM, if (services) 250_000.0 else 130_000.0, if (price == null) Corridor.MOST else 45) { lat, lon, radius -> nearby(kinds, lat, lon, radius, 12) }
        val cheap = if (price == null) emptyList() else close.mapNotNull { p -> price(p.first.lat, p.first.lon)?.let { p to it } }.sortedBy { it.second }.take(7).map { it.first }
        val near = if (cheap.isEmpty()) close.take(Corridor.MOST) else (close.take(5) + cheap).distinct().sortedBy { it.second }
        if (near.isEmpty()) return@withContext emptyList()
        val (c, w) = runCatching { openRouting() }.getOrNull() ?: return@withContext emptyList()
        val now = conditions()
        val heading = from.getOrElse(2) { Double.NaN }
        fun cost(via: DoubleArray) = runCatching { Planner.plan(c, w, from[0], from[1], to[0], to[1], heading, avoid and AVOID_ONLY, now, via).use { p -> p.options.first().let { Triple(it.seconds, it.metres, it.closed) } } }.getOrNull()
        val plain = cost(stops) ?: return@withContext emptyList()
        val out = mutableListOf<OnTheWay>()
        for ((p, at) in near) {
            kotlinx.coroutines.currentCoroutineContext().let { it[Job]?.let { j -> if (!j.isActive) throw kotlinx.coroutines.CancellationException() } }
            val by = cost(doubleArrayOf(p.lat, p.lon) + stops) ?: continue
            if (by.third && !plain.third) continue
            val extra = maxOf(0.0, by.first - plain.first)
            if (extra <= MOST_EXTRA_S) out += OnTheWay(p, at, extra, maxOf(0.0, by.second - plain.second))
            if (out.size >= (if (cheap.isEmpty()) most else 12)) break
        }
        out
    }

    /** Driving with no destination, from now on; null while the offline data is not there. */
    fun freeDrive(): com.drivemate.app.engine.FreeDrive? = runCatching { val (c, w) = openRouting(); com.drivemate.app.engine.FreeDrive(c, w) }.getOrNull()

    /** Finds the rules' roads in the map, once for each edition: seconds, so ahead of time. */
    fun bindRules() {
        runCatching { com.drivemate.app.engine.RoadRules.bind(openRouting().first, core.coreFile.parentFile!!) }
    }

    /** What the driver has blocked, as closed roads. Set by the app. */
    var blocked: () -> List<com.drivemate.app.online.OnlineIncident> = { emptyList() }

    @Synchronized
    internal fun goRound(list: List<com.drivemate.app.online.OnlineIncident>) {
        runCatching { com.drivemate.app.online.TrafficLayer.setLive(openRouting().first, list + blocked()) }
    }

    /** Whether there is a way from here to [to] that does not use a closed road. Call off the main thread. */
    fun wayRound(e: com.drivemate.app.engine.GpsFilter.Estimate, to: DoubleArray, stops: DoubleArray, avoid: Int): Boolean = runCatching {
        val (c, w) = openRouting()
        Planner.plan(c, w, e.lat, e.lon, to[0], to[1], if (e.speedMps >= 3.0) e.headingDeg else Double.NaN, avoid and AVOID_ONLY, conditions(), stops).use { !it.options.first().closed }
    }.getOrDefault(false)

    /**
     * Another way from the car that is worth offering, or null. [rest]: the route still to drive, [now] its live traffic.
     * It must save three minutes and a twentieth of the time left, by the same live figures for both, or get round a closed road.
     */
    fun fasterWay(e: com.drivemate.app.engine.GpsFilter.Estimate, to: DoubleArray, stops: DoubleArray, avoid: Int, rest: DoubleArray,
        now: com.drivemate.app.online.TrafficResult?, closedAhead: Boolean, nowMs: Long, /** What it has to save, in minutes; 0: nothing is offered for time alone. */ fromMin: Int = 3): DriveController.FasterWay? {
        val best = runCatching {
            val (c, w) = openRouting()
            useRules(e.lat, e.lon)
            Planner.plan(c, w, e.lat, e.lon, to[0], to[1], if (e.speedMps >= 3.0) e.headingDeg else Double.NaN, avoid, conditions(), stops).use { it.options.first() }
        }.getOrNull() ?: return null
        if (best.closed || best.limits.any { !it.endsThere } || com.drivemate.app.online.TrafficLayer.newRoadM(rest, best.points) < 300) return null
        val saves = now?.let { n -> online.traffic(best.points)?.let { n.travelS - it.travelS } }
        val until = nowMs + 30_000
        if (closedAhead) return DriveController.FasterWay(saves?.takeIf { it >= 60 }, true, until)
        return if (fromMin > 0 && saves != null && saves >= maxOf(fromMin * 60.0, (now?.travelS ?: 0.0) * 0.05)) DriveController.FasterWay(saves, false, until) else null
    }

    val core = CoreDownloader(context).also { c ->
        // Two trips from one end of the country to the other: they need every level of the network and both files.
        c.tryOut = { dir ->
            RoutingCore.open(File(dir, "uk.dmcore").path).use { core ->
                WayDetails.open(File(dir, "uk.dmcore.ways").path).use { w ->
                    for (t in listOf(doubleArrayOf(51.5074, -0.1278, 53.4808, -2.2426), doubleArrayOf(55.9533, -3.1883, 51.4816, -3.1791)))
                        Planner.plan(core, w, t[0], t[1], t[2], t[3], Double.NaN, 0).use { if (it.options.isEmpty()) throw IOException("No route") }
                }
            }
        }
    }
    val searchData = SearchData(context)
    private var routingCore: RoutingCore? = null
    private var ways: WayDetails? = null
    private var walking: com.drivemate.app.engine.WalkPaths? = null
    @Volatile private var search = Search()
    private val _preview = MutableStateFlow<Preview?>(null)
    val preview: StateFlow<Preview?> = _preview.asStateFlow()
    private val _drive = MutableStateFlow<DriveController?>(null)
    val drive: StateFlow<DriveController?> = _drive.asStateFlow()
    private var job: Job? = null
    private var planJob: Job? = null

    /** Downloads the routing core, then the search file. */
    /** Removes the offline routing and search data. Not while a drive is running. */
    fun deleteOffline(): Boolean {
        if (drive.value != null) return false
        core.delete()
        searchData.delete()
        return true
    }

    /** The newest routing data there is, for a first download; null when that cannot be found out. Set by the app. */
    var newestRouting: () -> CoreDownloader.Edition? = { null }

    /** Forgets the open files after an update. They are not closed: a plan may be using them this moment. */
    @Synchronized
    fun reopen() {
        routingCore = null
        ways = null
        walking = null
    }

    /** After a new search file has come. The one before is not closed: a search may be using it this moment. */
    fun reopenSearch() { search = Search() }

    fun download(allowMobileData: Boolean) {
        if (job?.isActive == true) return
        val last = job
        job = scope.launch {
            last?.join() // one that was stopped may still be letting go of its files
            core.download(allowMobileData, newestRouting)
            if (core.installed() && (allowMobileData || core.onWifi())) searchData.download().also { if (it) reopenSearch() }
        }
    }

    /** Stops the download. What has come is kept, and the next one carries on from there. */
    fun stopDownload() {
        job?.cancel()
    }

    fun ready() = core.installed() && searchData.installed()

    /** The way on foot between two places, by our own map; null when the footpaths are not on the phone or there is no way. Off the main thread. */
    fun walk(fromLat: Double, fromLon: Double, toLat: Double, toLon: Double): com.drivemate.app.engine.WalkPaths.Way? {
        if (!core.installed()) return null
        return runCatching {
            val (c, w) = openRouting()
            val p = synchronized(this) { walking ?: com.drivemate.app.engine.WalkPaths.open(File(core.coreFile.parentFile, com.drivemate.app.engine.WalkPaths.FILE).path)?.also { walking = it } }
            p?.way(c, w, fromLat, fromLon, toLat, toLon)
        }.getOrNull()
    }

    /** Offline places of a kind near a point (call off the main thread). */
    fun nearby(kinds: List<String>, lat: Double, lon: Double, radiusM: Double = 10_000.0, limit: Int = 20): List<Search.Result> {
        if (search.isEmpty() && searchData.installed()) runCatching { search.add(searchData.file.path) }
        return search.nearby(kinds, lat, lon, radiusM, limit)
    }

    /** The town or village a point is in or near, "" if unknown. Call off the main thread. */
    fun placeName(lat: Double, lon: Double): String {
        if (search.isEmpty() && searchData.installed()) runCatching { search.add(searchData.file.path) }
        return search.nearestPlace(lat, lon)
    }

    /** The road the car is on (name, else number), "" if unknown. Call off the main thread. */
    fun roadAt(lat: Double, lon: Double, headingDeg: Double): String {
        if (!core.installed()) return ""
        return runCatching { val (c, w) = openRouting(); Engine.roadAt(c, w, lat, lon, headingDeg) }.getOrDefault("")
    }

    /** How long it takes from here to [to] by the best route, offline; null when there is none. Call off the main thread. */
    fun tripTime(to: SavedPlace, lat: Double, lon: Double, avoid: Int): com.drivemate.app.ui.TripTime? {
        if (!core.installed()) return null
        return runCatching {
            val (c, w) = openRouting()
            Planner.plan(c, w, lat, lon, to.lat, to.lon, Double.NaN, avoid and AVOID_ONLY, conditions()).use { p ->
                p.options.firstOrNull()?.let { com.drivemate.app.ui.TripTime(it.seconds, it.metres) }
            }
        }.getOrNull()
    }

    /** Where one of the phone's contacts lives, or null when the address is not on the map. Call off the main thread. */
    fun locate(c: com.drivemate.app.data.Contact, online: com.drivemate.app.online.Online): SavedPlace? =
        com.drivemate.app.data.Contacts.locate(c, { q, lat, lon -> search(q, lat, lon) }, online::search)

    /** Offline place search for a stop, near the car. Call off the main thread. */
    fun searchStops(text: String, nearLat: Double?, nearLon: Double?): List<Search.Result> =
        if (text.isBlank()) emptyList() else search(text, nearLat, nearLon).take(6)

    /** Offline search near the car (or the last place known). Call off the main thread. */
    fun search(text: String, nearLat: Double?, nearLon: Double?, addresses: List<SavedPlace> = emptyList()): List<Search.Result> {
        val words = text.trim().lowercase().split(Regex("""[ ,]+"""))
        val saved = addresses.filter { a ->
            val parts = a.name.lowercase().split(Regex("""[ ,]+"""))
            words.all { word -> parts.any { if (word.firstOrNull()?.isDigit() == true) it == word else it.startsWith(word) } }
        }.map { a -> Search.Result(a.name, a.area, Search.Kind.Address, a.lat, a.lon, -1.0) }
        if (search.isEmpty() && searchData.installed()) {
            try {
                search.add(searchData.file.path)
            } catch (_: IOException) {
                return saved
            }
        }
        return saved + search.query(text, nearLat, nearLon, 25)
    }

    @Synchronized
    private fun openRouting(): Pair<RoutingCore, WayDetails> {
        if (closed) throw IOException("closed")
        val c = routingCore ?: try {
            core.opening()
            RoutingCore.open(core.coreFile.path)
        } catch (e: IOException) {
            // A new map that will not open: the one before is still there.
            if (!core.goBack()) throw e
            ways = null
            RoutingCore.open(core.coreFile.path)
        }.also {
            routingCore = it
            scope.launch { delay(20_000); core.works() }
        }
        val w = ways ?: WayDetails.open(File(core.coreFile.parentFile, "uk.dmcore.ways").path).also { ways = it }
        return c to w
    }

    /** Plans up to three routes from the car to [to] for the preview. */
    fun showPreview(to: SavedPlace, fromLat: Double, fromLon: Double, headingDeg: Double?, avoid: Int, stops: List<SavedPlace> = emptyList(), /** Which of [Preview.waysIn]; null: the best. */ wayIn: Int? = null) {
        planJob?.cancel()
        _preview.value?.plan?.close()
        val from = doubleArrayOf(fromLat, fromLon, headingDeg ?: Double.NaN)
        val asked = Preview(to, stops = stops, from = from)
        _preview.value = asked
        val via = stops.places()
        planJob = scope.launch {
            val ways = withContext(Dispatchers.Default) { waysIn(to, fromLat, fromLon) }
            val pick = (wayIn ?: 0).coerceIn(0, maxOf(0, ways.size - 1))
            val aim = ways.getOrNull(pick) ?: WayIn(WayIn.Kind.Middle, to.lat, to.lon)
            val result = withContext(Dispatchers.Default) {
                try {
                    val (c, w) = openRouting()
                    val rules = useRules(fromLat, fromLon) || !vehicle().kind.sized
                    Preview(to, Planner.plan(c, w, fromLat, fromLon, aim.lat, aim.lon, headingDeg ?: Double.NaN, avoid, conditions(), via), planning = false, stops = stops, from = from, rulesReady = rules, waysIn = ways, wayIn = pick).also { core.works() }
                } catch (e: IOException) {
                    Preview(to, error = e.message ?: "No route", planning = false, stops = stops, from = from, waysIn = ways, wayIn = pick)
                }
            }
            // An answer to a question that is not asked any more (another place, other stops) is thrown away.
            if (_preview.value === asked) _preview.value = result else {
                result.plan?.close()
                return@launch
            }
            // Live traffic for each route, if the driver gave a TomTom key.
            var plan = result.plan ?: return@launch
            launch {
                val o = plan.options.first()
                val w = weather(o.points, 0.0, o.seconds)
                val cur = _preview.value
                if (w != null && cur?.to == to) _preview.value = cur.copy(weather = w)
            }
            if (!online.canTrouble) {
                withContext(Dispatchers.Default) { goRound(emptyList()) }
                return@launch
            }
            // The trouble on the way, then the routes again, round it.
            val live = withContext(Dispatchers.Default) {
                if (learnTrouble(plan.options.first().points, whole = true).isNullOrEmpty()) null
                else runCatching { val (c, w) = openRouting(); Planner.plan(c, w, fromLat, fromLon, aim.lat, aim.lon, headingDeg ?: Double.NaN, avoid, conditions(), via) }.getOrNull()
            }
            if (live != null) {
                val cur = _preview.value
                if (cur?.plan !== plan || cur.picked) live.close() else {
                    _preview.value = cur.copy(plan = live, selected = 0)
                    plan.close()
                    plan = live
                }
            }
            if (!online.canTraffic) return@launch // closures only: no times
            for (o in plan.options) {
                val t = withContext(Dispatchers.IO) { online.traffic(o.points) } ?: continue
                val cur = _preview.value ?: return@launch
                if (cur.plan !== plan) return@launch
                _preview.value = cur.copy(traffic = cur.traffic + (o.index to t))
            }
            // The quickest with the traffic now, unless the driver has picked one, it is shut or it was not the quickest that was asked for.
            val cur = _preview.value ?: return@launch
            if (cur.plan !== plan || cur.picked || cur.traffic.size < plan.options.size || plan.options.first().goal != com.drivemate.app.data.RouteGoal.Quickest || avoid and com.drivemate.app.data.EASY_BIT != 0) return@launch
            val open = plan.options.filter { !it.closed }.ifEmpty { plan.options }
            _preview.value = cur.copy(selected = open.minBy { it.secondsWith(cur.traffic[it.index]?.delayS) }.index)
        }
    }

    fun select(index: Int) {
        _preview.value = _preview.value?.copy(selected = index, picked = true)
    }

    /** The turns of the route picked in the preview, in order. Call off the main thread. */
    fun turns(avoid: Int): List<Navigation.Step> {
        val p = _preview.value ?: return emptyList()
        val plan = p.plan ?: return emptyList()
        return runCatching { val (c, w) = openRouting(); plan.steps(p.selected, c, w, avoid) }.getOrDefault(emptyList())
    }

    fun closePreview() {
        planJob?.cancel()
        _preview.value?.plan?.close()
        _preview.value = null
    }

    /** Drives the selected route of the preview. Returns null, or why it could not start. */
    fun startDrive(voice: Voice, avoid: Int, sectionFrom: SavedPlace? = null, sectionTo: SavedPlace? = null, onRoute: (DoubleArray, DoubleArray, ByteArray) -> Unit): String? {
        val p = _preview.value ?: return "No route"
        val plan = p.plan ?: return p.error ?: "Still planning"
        if (p.planning || p.selected !in plan.options.indices) return "Still planning"
        return try {
            val (c, w) = openRouting()
            val nav = Navigation(c, w)
            if (sectionFrom != null && sectionTo != null)
                nav.setSection(sectionFrom.lat, sectionFrom.lon, sectionTo.lat, sectionTo.lon)
            nav.useLive() // first: the route is timed for the vehicle
            nav.startWith(plan, p.selected, avoid)
            // The stops are told to it as on a drive, so that a new route on the way still goes there.
            if (p.stops.isNotEmpty()) nav.setStops(p.stops.places(), p.from[0], p.from[1], p.from[2])?.let { why ->
                nav.close()
                return why
            }
            _drive.value?.close()
            val live = p.traffic[p.selected]
            _drive.value = DriveController(nav, voice, p.to.name, onRoute, p.aim.lat, p.aim.lon,
                plan.options[p.selected].secondsWith(live?.delayS), live, pace(),
                // A drive with a stop in it says nothing about how good the time was.
                if (p.stops.isEmpty()) onLearned else { _ -> }, if (p.stops.isEmpty()) onArrived else { _ -> }, avoid, p.stops, p.to).also {
                val all = plan.options
                it.why = com.drivemate.app.data.Why.picked(all[p.selected], all, all.associate { o -> o.index to if (all.all { x -> x.index in p.traffic }) o.secondsWith(p.traffic[o.index]?.delayS) else o.seconds },
                    listOfNotNull("motorways".takeIf { avoid and 1 != 0 }, "tolls".takeIf { avoid and 2 != 0 }, "ferries".takeIf { avoid and 4 != 0 }))
                if (wantsLandmarks()) it.landmarks(::nearby)
            }
            val ends = p.ends
            closePreview()
            // The car stands off the road: said once, before the first turn.
            if (ends.startM >= 40) voice.say("The road begins ${com.drivemate.app.ui.turnDistanceText(ends.startM)} to the ${com.drivemate.app.ui.windOf(ends.startDeg)}")
            null
        } catch (e: IOException) {
            e.message ?: "Could not start"
        }
    }

    /** Carries on with a drive that was cut off, from where the car is now. True when it is under way. */
    suspend fun resume(t: TripKeeper.Trip, lat: Double, lon: Double, headingDeg: Double, voice: Voice, sectionFrom: SavedPlace?, sectionTo: SavedPlace?,
        onRoute: (DoubleArray, DoubleArray, ByteArray) -> Unit): Boolean {
        var kept = emptyList<SavedPlace>()
        val made = withContext(Dispatchers.Default) {
            runCatching {
                val (c, w) = openRouting()
                useRules(lat, lon)
                val nav = Navigation(c, w)
                if (sectionFrom != null && sectionTo != null) nav.setSection(sectionFrom.lat, sectionFrom.lon, sectionTo.lat, sectionTo.lon)
                nav.useLive()
                val seconds = Planner.plan(c, w, lat, lon, t.to.lat, t.to.lon, headingDeg, t.avoid, conditions()).use { p ->
                    nav.startWith(p, 0, t.avoid)
                    p.options.first().seconds
                }
                if (t.stops.isNotEmpty() && nav.setStops(t.stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), lat, lon, headingDeg) == null) kept = t.stops
                nav to seconds
            }.getOrNull()
        } ?: return false
        if (_drive.value != null || _preview.value != null) {
            made.first.close()
            return false
        }
        _drive.value = DriveController(made.first, voice, t.to.name, onRoute, t.to.lat, t.to.lon, made.second, null, pace(), {}, {}, t.avoid, kept).also { if (wantsLandmarks()) it.landmarks(::nearby) }
        return true
    }

    fun endDrive() {
        _drive.value?.close()
        _drive.value = null
        trip.value = null
    }

    private companion object {
        val HOME = Regex("(?i)(home|work|your car|dropped pin|.*\\b(road|street|lane|avenue|close|drive|crescent|terrace|gardens|grove|court|mews|rise|cottage|farm|flat .*)|[a-z]{1,2}[0-9][0-9a-z]? ?[0-9][a-z]{2})")
        /** A stop that costs more than this is not on the way. */
        const val MOST_EXTRA_S = 25 * 60.0
    }

    /** From now on nothing that is still at work for it may open the roads again, or change the list of live ones, which the whole app shares. */
    private var closed = false

    @Synchronized
    fun close() {
        closed = true
        endDrive()
        closePreview()
        search.close()
        routingCore?.close()
        routingCore = null
        ways?.close()
        ways = null
    }
}
