package com.drivemate.app.routing

import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** One drive: feeds GPS estimates to the navigator, speaks its prompts, and chimes once when over the limit. */
class DriveController(private val navigation: Navigation, private val voice: Voice, val destinationName: String) {
    data class Ui(
        val state: Navigation.State? = null,
        val steps: List<Navigation.Step> = emptyList(),
        val speedMph: Int = 0,
        val overLimit: Boolean = false,
        val newRouteUntil: Long = 0L,
        val gpsLost: Boolean = false,
        val lat: Double? = null,
        val lon: Double? = null,
        val heading: Double = 0.0,
        val route: DoubleArray = doubleArrayOf(),
    )

    private val _ui = MutableStateFlow(Ui(steps = navigation.steps,route = navigation.route))
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var wasOver = false

    fun onEstimate(e: GpsFilter.Estimate, nowMs: Long) {
        val s = navigation.update(e)
        s.say.forEach(voice::say)
        val mph = (e.speedMps * 2.236936).toInt()
        // Over the limit: speed shown red, one soft chime when it starts. Allow for speedometer error (+1 mph).
        val over = s.speedLimitMph > 0 && mph > s.speedLimitMph + 1
        if (over && !wasOver) voice.chime()
        wasOver = over
        val prev = _ui.value
        _ui.value = Ui(
            state = s,
            steps = navigation.steps,
            speedMph = mph,
            overLimit = over,
            newRouteUntil = if (s.rerouted) nowMs + 4000 else prev.newRouteUntil,
            gpsLost = e.coasting,
            lat = if(s.active&&!s.offRoute) s.snappedLat else e.lat,
            lon = if(s.active&&!s.offRoute) s.snappedLon else e.lon,
            heading = if(e.speedMps>1.5&&e.headingDeg.isFinite()) e.headingDeg else prev.heading,
            route = navigation.route,
        )
    }

    fun close() = navigation.close()
}
