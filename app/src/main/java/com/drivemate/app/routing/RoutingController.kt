package com.drivemate.app.routing

import android.content.Context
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
) {
    private fun conditions() = com.drivemate.app.engine.TripConditions.now(pace())

    /** The route preview: up to three routes to [to], one [selected]. */
    data class Preview(
        val to: SavedPlace,
        val plan: Planner? = null,
        val selected: Int = 0,
        val error: String? = null,
        val planning: Boolean = true,
        /** Live traffic per route option (online, with a TomTom key). */
        val traffic: Map<Int, com.drivemate.app.online.TrafficResult> = emptyMap(),
    )

    val core = CoreDownloader(context)
    val searchData = SearchData(context)
    private var routingCore: RoutingCore? = null
    private var ways: WayDetails? = null
    private val search = Search()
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
    }

    fun download(allowMobileData: Boolean) {
        if (job?.isActive == true) return
        job = scope.launch {
            core.download(allowMobileData, newestRouting)
            if (core.installed() && (allowMobileData || core.onWifi())) searchData.download()
        }
    }

    fun ready() = core.installed() && searchData.installed()

    /** Offline places of a kind near a point (call off the main thread). */
    fun nearby(kinds: List<String>, lat: Double, lon: Double): List<Search.Result> {
        if (search.isEmpty() && searchData.installed()) runCatching { search.add(searchData.file.path) }
        return search.nearby(kinds, lat, lon)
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
            Planner.plan(c, w, lat, lon, to.lat, to.lon, Double.NaN, avoid, conditions()).use { p ->
                p.options.firstOrNull()?.let { com.drivemate.app.ui.TripTime(it.seconds, it.metres) }
            }
        }.getOrNull()
    }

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
        val c = routingCore ?: RoutingCore.open(core.coreFile.path).also { routingCore = it }
        val w = ways ?: WayDetails.open(File(core.coreFile.parentFile, "uk.dmcore.ways").path).also { ways = it }
        return c to w
    }

    /** Plans up to three routes from the car to [to] for the preview. */
    fun showPreview(to: SavedPlace, fromLat: Double, fromLon: Double, headingDeg: Double?, avoid: Int) {
        planJob?.cancel()
        _preview.value?.plan?.close()
        _preview.value = Preview(to)
        planJob = scope.launch {
            val result = withContext(Dispatchers.Default) {
                try {
                    val (c, w) = openRouting()
                    Preview(to, Planner.plan(c, w, fromLat, fromLon, to.lat, to.lon, headingDeg ?: Double.NaN, avoid, conditions()), planning = false)
                } catch (e: IOException) {
                    Preview(to, error = e.message ?: "No route", planning = false)
                }
            }
            if (_preview.value?.to == to) _preview.value = result else {
                result.plan?.close()
                return@launch
            }
            // Live traffic for each route, if the driver gave a TomTom key.
            val plan = result.plan ?: return@launch
            if (!online.canTraffic) return@launch
            for (o in plan.options) {
                val t = withContext(Dispatchers.IO) { online.traffic(o.points) } ?: continue
                val cur = _preview.value ?: return@launch
                if (cur.plan !== plan) return@launch
                _preview.value = cur.copy(traffic = cur.traffic + (o.index to t))
            }
        }
    }

    fun select(index: Int) {
        _preview.value = _preview.value?.copy(selected = index)
    }

    fun closePreview() {
        planJob?.cancel()
        _preview.value?.plan?.close()
        _preview.value = null
    }

    /** Drives the selected route of the preview. Returns null, or why it could not start. */
    fun startDrive(voice: Voice, avoid: Int, sectionFrom: SavedPlace? = null, sectionTo: SavedPlace? = null, onRoute: (DoubleArray, DoubleArray) -> Unit): String? {
        val p = _preview.value ?: return "No route"
        val plan = p.plan ?: return p.error ?: "Still planning"
        return try {
            val (c, w) = openRouting()
            val nav = Navigation(c, w)
            if (sectionFrom != null && sectionTo != null)
                nav.setSection(sectionFrom.lat, sectionFrom.lon, sectionTo.lat, sectionTo.lon)
            nav.startWith(plan, p.selected, avoid)
            _drive.value?.close()
            val delay = p.traffic[p.selected]?.delayS
            _drive.value = DriveController(nav, voice, p.to.name, onRoute, p.to.lat, p.to.lon,
                plan.options[p.selected].secondsWith(delay), delay, pace(), onLearned)
            closePreview()
            null
        } catch (e: IOException) {
            e.message ?: "Could not start"
        }
    }

    fun endDrive() {
        _drive.value?.close()
        _drive.value = null
    }

    fun close() {
        endDrive()
        closePreview()
        search.close()
        routingCore?.close()
        routingCore = null
        ways?.close()
        ways = null
    }
}
