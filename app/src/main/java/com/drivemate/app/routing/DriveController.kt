package com.drivemate.app.routing

import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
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
    private val onRoute: (points: DoubleArray, markers: DoubleArray) -> Unit = { _, _ -> },
    private val toLat: Double = 0.0,
    private val toLon: Double = 0.0,
    private val plannedSeconds: Double = 0.0,
    initialDelay: Double? = null,
    /** The driver's pace when the drive began. */
    private val pace: Double = 1.0,
    /** At the end of a drive that kept to its route: its real time over ours at pace 1. */
    private val onLearned: (Double) -> Unit = {},
) {
    data class Ui(
        val state: Navigation.State? = null,
        val plannedS: Double = 0.0,
        val actualS: Double? = null,
        val routeChanged: Boolean = false,
        val steps: List<Navigation.Step> = emptyList(),
        val speedMph: Int = 0,
        val overLimit: Boolean = false,
        /** The way the car points, for the compass. */
        val headingDeg: Double = 0.0,
        val newRouteUntil: Long = 0L,
        val gpsLost: Boolean = false,
        /** Location services are off: no GPS at all until the driver turns them on. */
        val gpsOff: Boolean = false,
        /** Location permission was taken away during the drive. */
        val gpsDenied: Boolean = false,
        /** Live traffic delay on the rest of the route (online, with a TomTom key), or null. */
        val trafficDelayS: Double? = null,
        /** Where the driver was going (for parking near it on arrival). */
        val toLat: Double = 0.0,
        val toLon: Double = 0.0,
    )

    private val _ui = MutableStateFlow(Ui(steps = navigation.steps, toLat = toLat, toLon = toLon))
    private val startMs = android.os.SystemClock.elapsedRealtime()
    @Volatile private var trafficDelay: Double? = initialDelay

    /** The route's points now (for the traffic refresh). */
    fun routePoints(): DoubleArray = navigation.routePoints()

    /** Adds a stop: the route goes from the car, through the stop, to the destination. Null when planned, else why not. */
    fun addStop(lat: Double, lon: Double): String? {
        val s = _ui.value.state ?: return "Waiting for your position"
        val error = navigation.addStop(lat, lon, s.snappedLat, s.snappedLon)
        if (error == null) {
            onRoute(navigation.routePoints(), navigation.routeMarkers())
            _ui.value = _ui.value.copy(steps = navigation.steps, routeChanged = true)
        }
        return error
    }

    /** How far along the route the car is, for the traffic refresh. */
    fun alongM(): Double = _ui.value.state?.alongM ?: 0.0

    /** A new live traffic delay for the rest of the route (null: none known). */
    fun setTrafficDelay(seconds: Double?) {
        trafficDelay = seconds
        _ui.value = _ui.value.copy(trafficDelayS = seconds)
    }

    /** Live trouble on the route [on] (its points); dropped if the route has changed since. */
    fun setIncidents(on: DoubleArray, laid: DoubleArray) {
        if (on.contentEquals(navigation.routePoints())) navigation.setIncidents(laid)
    }

    /** Speed limits and lanes from online for the route [on]; dropped if the route has changed since. */
    fun setRoadFacts(on: DoubleArray, facts: com.drivemate.app.online.TrafficLayer.LaidFacts) {
        if (!on.contentEquals(navigation.routePoints())) return
        navigation.setProvider(facts)
        _ui.value = _ui.value.copy(steps = navigation.steps)
    }

    /** Called with every place so far where the maps disagree, each time there is another. */
    var onDifferences: (List<Navigation.Difference>) -> Unit = {}
    private var differences = 0
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var wasOver = false
    private var movingSince = 0L
    private var learned = false

    init {
        onRoute(navigation.routePoints(), navigation.routeMarkers())
    }

    fun onEstimate(e: GpsFilter.Estimate, nowMs: Long) {
        // With live traffic its delay is added to clear roads; without, the usual delay for the time is in the time.
        val now = com.drivemate.app.engine.TripConditions.now(pace)
        navigation.setConditions(if (trafficDelay == null) now else now.copy(busyness = com.drivemate.app.engine.TripConditions.QUIET))
        if (movingSince == 0L && e.speedMps > 2.0) movingSince = android.os.SystemClock.elapsedRealtime()
        val s = navigation.update(e)
        if (s.rerouted) {
            trafficDelay = null // it was for the old route
            onRoute(navigation.routePoints(), navigation.routeMarkers())
        }
        s.say.forEach(voice::say)
        if (s.differences > differences) {
            differences = s.differences
            onDifferences(navigation.differences())
        }
        val mph = (e.speedMps * 2.236936).toInt()
        // Over the limit: speed shown red, one soft chime when it starts. Allow for speedometer error (+1 mph).
        val over = s.speedLimitMph > 0 && mph > s.speedLimitMph + 1
        if (over && !wasOver) voice.chime()
        wasOver = over
        val prev = _ui.value
        if (s.arrived && !learned) {
            learned = true
            // Only a whole drive on one route says how good our time was. Not one with a stop added or a new route.
            val took = (android.os.SystemClock.elapsedRealtime() - movingSince) / 1000.0
            if (movingSince > 0 && !prev.routeChanged && !s.rerouted && plannedSeconds >= 180.0) onLearned(took / (plannedSeconds / pace))
        }
        _ui.value = Ui(
            state = s,
            plannedS = plannedSeconds,
            actualS = prev.actualS ?: if (s.arrived) (android.os.SystemClock.elapsedRealtime() - startMs) / 1000.0 else null,
            routeChanged = prev.routeChanged || s.rerouted,
            steps = navigation.steps,
            speedMph = mph,
            overLimit = over,
            headingDeg = if (e.speedMps > 1.5 && !e.headingDeg.isNaN()) e.headingDeg else prev.headingDeg,
            newRouteUntil = if (s.rerouted) nowMs + 4000 else prev.newRouteUntil,
            gpsLost = e.coasting,
            trafficDelayS = trafficDelay,
            toLat = toLat, toLon = toLon,
        )
    }

    /** Location status from the GPS source. Called every second, and when it changes. */
    fun gpsStatus(providerOn: Boolean, permitted: Boolean) {
        val cur = _ui.value
        if (cur.gpsOff == !providerOn && cur.gpsDenied == !permitted) return
        _ui.value = cur.copy(gpsOff = !providerOn, gpsDenied = !permitted)
    }

    fun close() = navigation.close()
}
