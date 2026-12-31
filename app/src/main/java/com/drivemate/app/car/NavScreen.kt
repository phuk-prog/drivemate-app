package com.drivemate.app.car

import android.os.SystemClock
import android.text.SpannableString
import androidx.car.app.AppManager
import androidx.car.app.CarContext
import androidx.car.app.Screen
import androidx.car.app.model.Action
import androidx.car.app.model.ActionStrip
import androidx.car.app.model.Alert
import androidx.car.app.model.CarColor
import androidx.car.app.model.CarText
import androidx.car.app.model.DateTimeWithZone
import androidx.car.app.model.Distance
import androidx.car.app.model.Template
import androidx.car.app.navigation.NavigationManager
import androidx.car.app.navigation.NavigationManagerCallback
import androidx.car.app.navigation.model.Destination
import androidx.car.app.navigation.model.Maneuver
import androidx.car.app.navigation.model.MessageInfo
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.navigation.model.RoutingInfo
import androidx.car.app.navigation.model.Step
import androidx.car.app.navigation.model.TravelEstimate
import androidx.car.app.navigation.model.Trip
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.MPH_PER_MPS
import com.drivemate.app.engine.Navigation
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.title
import com.drivemate.app.ui.warningFor
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import java.time.ZonedDateTime

/**
 * The main car screen: the map, and while driving the turn, distance, next
 * step and arrival time (also sent to the car's instrument cluster). Buttons:
 * search, favourites, end the drive.
 */
class NavScreen(car: CarContext, private val map: CarMap) : Screen(car) {
    private val app = car.applicationContext as DriveMateApp
    private val nav = car.getCarService(NavigationManager::class.java)
    private var navigating = false
    private var lastDraw = 0L

    init {
        nav.setNavigationManagerCallback(object : NavigationManagerCallback {
            override fun onStopNavigation() {
                app.endDrive()
            }

            override fun onAutoDriveEnabled() {
                app.test.on = true
            }
        })
        lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onCreate(owner: LifecycleOwner) {
                lifecycleScope.launch {
                    app.routing.drive.collectLatest { d -> watch(d) }
                }
                lifecycleScope.launch { app.free.collect { invalidate() } }
                lifecycleScope.launch { app.settings.values.map { it.voice }.distinctUntilChanged().collect { invalidate() } }
                lifecycleScope.launch {
                    app.gps.state.collect { st ->
                        if (app.routing.drive.value == null) {
                            map.speedMph = st.estimate?.let { (it.speedMps * MPH_PER_MPS).toInt() } ?: -1
                            val f = app.free.value?.ui?.value
                            map.limitMph = f?.state?.limitMph ?: 0
                            map.overLimit = f?.overLimit == true
                        }
                    }
                }
            }

            override fun onDestroy(owner: LifecycleOwner) {
                if (navigating) nav.navigationEnded()
            }
        })
    }

    private suspend fun watch(d: DriveController?) {
        if (d == null) {
            if (navigating) nav.navigationEnded()
            navigating = false
            map.limitMph = 0
            map.overLimit = false
            invalidate()
            return
        }
        if (!navigating) {
            nav.navigationStarted()
            navigating = true
        }
        d.ui.collectLatest { ui ->
            map.speedMph = ui.speedMph
            map.limitMph = if (ui.gpsLost) 0 else ui.state?.speedLimitMph ?: 0
            map.overLimit = ui.overLimit
            // The car screen asks for few redraws: about one a second. What comes sooner waits its turn, unless newer news takes its place.
            val wait = lastDraw + 900 - SystemClock.elapsedRealtime()
            if (wait > 0) delay(wait)
            lastDraw = SystemClock.elapsedRealtime()
            trip(ui)?.let { nav.updateTrip(it) }
            warn(ui)
            invalidate()
        }
    }

    private var warned = ""

    /** What the phone shows in its pill, for the car: only what matters most ([com.drivemate.app.data.Danger.onCar]), each once. */
    private fun warn(ui: DriveController.Ui) {
        val s = ui.state ?: return
        if (carContext.carAppApiLevel < 5) return // cars before that have no such cards: the voice says it
        val w = if (s.arrived || ui.gpsLost) null else warningFor(s, app.settings.values.value.quiet, only = { it.onCar })
        val what = w?.title.orEmpty()
        if (what == warned) return
        warned = what
        val cards = carContext.getCarService(AppManager::class.java)
        if (w == null) return cards.dismissAlert(ALERT)
        runCatching { cards.showAlert(Alert.Builder(ALERT, CarText.create(w.trouble.ifEmpty { what }), 10_000).setSubtitle(CarText.create(w.text)).build()) }
    }

    private fun fuel(): Action = Action.Builder().setTitle(if (app.choices().vehicle.kind == com.drivemate.app.data.VehicleKind.Electric) "Charge" else "Fuel").setOnClickListener { screenManager.push(CarFuelScreen(carContext)) }.build()

    override fun onGetTemplate(): Template {
        val strip = ActionStrip.Builder()
        val drive = app.routing.drive.value
        if (drive == null) {
            strip.addAction(
                Action.Builder().setTitle("Search").setOnClickListener { screenManager.push(CarSearchScreen(carContext)) }.build(),
            )
            strip.addAction(
                Action.Builder().setTitle("Places").setOnClickListener { screenManager.push(CarPlacesScreen(carContext)) }.build(),
            )
            strip.addAction(fuel())
            // The road's limit and its cameras, with nowhere to go to.
            strip.addAction(
                if (app.free.value == null) Action.Builder().setTitle("Just drive").setOnClickListener { app.startFreeDrive() }.build()
                else Action.Builder().setTitle("Stop").setOnClickListener { app.stopFreeDrive() }.build(),
            )
        } else {
            if (drive.ui.value.faster != null) strip.addAction(Action.Builder().setTitle("Faster way").setOnClickListener { app.scope.launch { drive.off { takeFaster() } } }.build())
            val on = app.settings.values.value.voice
            strip.addAction(Action.Builder().setTitle(if (on) "Mute" else "Sound on").setOnClickListener { app.settings.update { it.copy(voice = !on) } }.build())
            strip.addAction(Action.Builder().setTitle("More").setOnClickListener { screenManager.push(CarMoreScreen(carContext)) }.build())
            strip.addAction(Action.Builder().setTitle("End").setOnClickListener { app.endDrive() }.build())
        }
        val b = NavigationTemplate.Builder()
            .setActionStrip(strip.build())
            .setMapActionStrip(ActionStrip.Builder().addAction(Action.PAN).build())
            .setBackgroundColor(CarColor.createCustom(0xFF0F2B6B.toInt(), 0xFF0F2B6B.toInt()))
        val ui = drive?.ui?.value
        val s = ui?.state
        when {
            drive == null -> {}
            s == null -> b.setNavigationInfo(MessageInfo.Builder("Starting…").build())
            s.arrived -> b.setNavigationInfo(MessageInfo.Builder("You have arrived").setText(drive.destinationName).build())
            s.offRoute -> b.setNavigationInfo(MessageInfo.Builder("Finding a new route…").build())
            s.turnRound -> b.setNavigationInfo(MessageInfo.Builder("Turn round where it is safe").build())
            else -> {
                val step = ui.steps.getOrNull(s.stepIndex)
                if (step != null) {
                    val pass = if (ui.unsure || !s.onRoute) null else ui.passes.getOrNull(s.passIndex)
                    val info = RoutingInfo.Builder()
                    if (pass != null) {
                        // Some lanes leave the road before the next turn: which stay on it, with the turn after.
                        info.setCurrentStep(carStep(passStep(pass, s), true), distance(s.toPassM)).setNextStep(carStep(step))
                    } else {
                        info.setCurrentStep(carStep(here(step, s), s.showLanes(ui.unsure) && step.lanesAt(s.laneStage) != null, s.turnNumber), distance(s.toReadyM))
                        ui.steps.getOrNull(s.thenIndex)?.let { info.setNextStep(carStep(it)) }
                    }
                    b.setNavigationInfo(info.build())
                }
                b.setDestinationTravelEstimate(estimate(s.remainingM, s.remainingS + (ui.trafficDelayS ?: 0.0)))
            }
        }
        return b.build()
    }

    /** The step with the lanes that are on the road now. */
    private fun here(step: Navigation.Step, s: Navigation.State): Navigation.Step {
        val now = step.lanesAt(s.laneStage) ?: return step
        return step.copy(laneArrows = now.arrows, laneUse = now.use, laneFollow = now.follow, laneBest = now.best)
    }

    private fun passStep(pass: Navigation.Pass, s: Navigation.State) = pass.lanesAt(s.laneStage).let { now -> Navigation.Step(
        Navigation.Maneuver.Continue, 0, "", "", s.roadRefStyle, "", pass.label(s.roadRefStyle == Navigation.RefStyle.Motorway),
        now.arrows, now.use, 0.0, 0.0, laneFollow = now.follow, laneBest = now.best,
    ) }

    private fun carStep(st: Navigation.Step, approaching: Boolean = false, /** Which turn to its side it is from here, when it is not the first. */ number: Int = 0): Step {
        val type = CarIcons.type(st)
        val icon = CarIcons.maneuver(st.type, if (st.type == Navigation.Maneuver.Roundabout && st.ringExitDeg >= 0) st.ringExitDeg else st.turnDeg, st.roundaboutExit, st.ringArmsDeg, st.text)
        val m = Maneuver.Builder(type).setIcon(icon)
        if (type == Maneuver.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE) {
            if (st.roundaboutExit > 0) m.setRoundaboutExitNumber(st.roundaboutExit)
            m.setRoundaboutExitAngle(CarIcons.roundBy(st))
        }
        val side = if (st.type == Navigation.Maneuver.Left) "left" else "right"
        val cue = if (number in 2..3 && st.text.startsWith("Turn $side")) (if (number == 2) "2nd " else "3rd ") + side + st.text.removePrefix("Turn $side") else st.text.ifEmpty { st.road }
        val b = Step.Builder(SpannableString(cue)).setManeuver(m.build())
        if (approaching) CarIcons.addLanes(b, st)
        if (st.road.isNotEmpty()) b.setRoad(st.road)
        return b.build()
    }

    private fun trip(ui: DriveController.Ui): Trip? {
        val s = ui.state ?: return null
        val step = ui.steps.getOrNull(s.stepIndex) ?: return null
        val t = Trip.Builder()
            .addStep(carStep(here(step, s), s.passIndex < 0 && s.showLanes(ui.unsure) && step.lanesAt(s.laneStage) != null, s.turnNumber), estimate(s.toReadyM, 0.0))
            .addDestination(
                Destination.Builder().setName(ui.let { app.routing.drive.value?.destinationName ?: "" }).build(),
                estimate(s.remainingM, s.remainingS + (ui.trafficDelayS ?: 0.0)),
            )
        if (s.roadName.isNotEmpty()) t.setCurrentRoad(s.roadName)
        return t.build()
    }

    private fun estimate(metres: Double, seconds: Double): TravelEstimate {
        // To the nearest minute, as the phone says it.
        val at = ZonedDateTime.now().plusMinutes(Math.round(seconds / 60).coerceAtLeast(if (seconds > 0) 1 else 0))
        return TravelEstimate.Builder(distance(metres), DateTimeWithZone.create(at))
            .setRemainingTimeSeconds(seconds.toLong().coerceAtLeast(0))
            .build()
    }

    /** The same number and unit as on the phone, which the car writes in its own way. */
    private fun distance(m: Double): Distance {
        val d = com.drivemate.app.engine.Engine.displayDistance(m)
        val v = d.value.toDouble()
        val whole = v == Math.floor(v)
        return Distance.create(v, when (d.unit) {
            "yds" -> Distance.UNIT_YARDS
            "m" -> Distance.UNIT_METERS
            "km" -> if (whole) Distance.UNIT_KILOMETERS else Distance.UNIT_KILOMETERS_P1
            else -> if (whole) Distance.UNIT_MILES else Distance.UNIT_MILES_P1
        })
    }

    private companion object { const val ALERT = 1 }
}
