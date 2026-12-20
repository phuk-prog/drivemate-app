package com.drivemate.app.routing

import android.content.Context
import android.os.SystemClock
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.voice.Voice
import java.io.File
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.IOException

/** Owns the routing core download and the open core, and plans test routes for the test screen. */
class RoutingController(context: Context, private val scope: CoroutineScope) {
    data class Place(val name: String, val lat: Double, val lon: Double)

    data class Planned(
        val to: Place,
        val fromName: String,
        val miles: Double,
        val minutes: Double,
        val alternatives: Int,
        val planMs: Double,
        val error: String? = null,
    )

    val downloader = CoreDownloader(context)
    private val _planned = MutableStateFlow<Planned?>(null)
    val planned: StateFlow<Planned?> = _planned.asStateFlow()
    private var core: RoutingCore? = null
    private var ways: WayDetails? = null
    private val _drive = MutableStateFlow<DriveController?>(null)
    val drive: StateFlow<DriveController?> = _drive.asStateFlow()
    private var job: Job? = null

    val testPlaces = listOf(
        Place("Cardiff Castle", 51.4822, -3.1812),
        Place("London Paddington", 51.5154, -0.1755),
        Place("Edinburgh Castle", 55.9486, -3.1999),
        Place("Bristol Temple Meads", 51.4491, -2.5813),
    )

    fun download(allowMobileData: Boolean) {
        if (job?.isActive == true) return
        job = scope.launch { downloader.download(allowMobileData) }
    }

    /** Plans from [fromLat]/[fromLon] (the car), or from Bristol when there is no GPS fix yet. */
    fun plan(to: Place, fromLat: Double?, fromLon: Double?, headingDeg: Double?) {
        scope.launch {
            val fromName = if (fromLat != null) "your location" else "Bristol Temple Meads"
            val lat = fromLat ?: 51.4491
            val lon = fromLon ?: -2.5813
            _planned.value = withContext(Dispatchers.Default) {
                try {
                    val c = core ?: RoutingCore.open(downloader.coreFile.path).also { core = it }
                    val t0 = SystemClock.elapsedRealtimeNanos()
                    val routes = c.routes(lat, lon, to.lat, to.lon, RoutingCore.Options(headingDeg = headingDeg ?: Double.NaN, wanted = 3))
                    val ms = (SystemClock.elapsedRealtimeNanos() - t0) / 1e6
                    val best = routes.first()
                    Planned(to, fromName, best.metres / 1609.344, best.seconds / 60.0, routes.size - 1, ms)
                } catch (e: IOException) {
                    Planned(to, fromName, 0.0, 0.0, 0, 0.0, error = e.message ?: "No route")
                }
            }
        }
    }

    /** Starts a drive to [to] from the car's position. Returns null, or why it could not start. */
    fun startDrive(
        to: Place, fromLat: Double, fromLon: Double, headingDeg: Double?, voice: Voice, onRoute: (DoubleArray) -> Unit,
    ): String? {
        return try {
            val c = core ?: RoutingCore.open(downloader.coreFile.path).also { core = it }
            val w = ways ?: WayDetails.open(File(downloader.coreFile.parentFile, "uk.dmcore.ways").path).also { ways = it }
            val nav = Navigation(c, w)
            val error = nav.start(fromLat, fromLon, to.lat, to.lon, headingDeg ?: Double.NaN)
            if (error != null) {
                nav.close()
                error
            } else {
                _drive.value?.close()
                _drive.value = DriveController(nav, voice, to.name, onRoute)
                null
            }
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
        core?.close()
        core = null
        ways?.close()
        ways = null
    }
}
