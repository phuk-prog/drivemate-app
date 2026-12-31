package com.drivemate.app

import android.Manifest
import androidx.activity.compose.BackHandler
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.map.DriveMap
import com.drivemate.app.ui.OfflineDataCard
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.LocalDmColors

/** The whole window. */
@Composable
internal fun MainWindow(activity: MainActivity) {
    val s = remember { MainState(activity) }
    s.asks = s.rememberAsks()
    // Back, with nowhere in the app to go back to: out of sight but kept, so that it is there at once next time.
    BackHandler { activity.moveTaskToBack(true) }
    androidx.compose.runtime.DisposableEffect(s) { onDispose { s.ear.stop() } }
    LaunchedEffect(s.allowed) { if (s.allowed) s.app.startGpsIfAllowed() }
    s.Watch()
    s.Themed()
}

@Composable
internal fun MainState.Themed() {
    val drive by routing.drive.collectAsState()
    val v by settings.values.collectAsState()
    val daylight = daylight()
    val sunny by app.sunlight.bright.collectAsState()
    DriveMateTheme(choice = v.theme, daylight = daylight, black = v.blackNight, sunny = v.sunTheme && sunny) {
        val show = remember(v.showSpeed, v.showLimit, v.mapView, v.alertsOnly, v.quiet, v.rerouting, v.screenStyle, v.nearTurn, drive == null) {
            com.drivemate.app.ui.DriveShow(v.showSpeed, v.showLimit, v.mapView == com.drivemate.app.data.MapView.North, v.alertsOnly, v.quiet, v.rerouting == com.drivemate.app.data.Rerouting.Manual, v.screenStyle != com.drivemate.app.data.ScreenStyle.Everything, v.nearTurn,
                oldMap = (com.drivemate.app.data.Ready.mapDays(routing.core.mapDate) ?: 0) > com.drivemate.app.data.Ready.OLD_DAYS) {
                if (!app.phoneMap.moved.value) settings.update { it.copy(mapView = it.mapView.next) }
            }
        }
        val night = LocalDmColors.current.dark
        androidx.compose.runtime.SideEffect {
            androidx.core.view.WindowCompat.getInsetsController(activity.window, activity.window.decorView)
                .isAppearanceLightStatusBars = drive == null && !night
        }
        AskPerson()
        SharedText()
        val d = drive
        if (d != null) Driving(d, show) else {
            if (!v.setupDone) FirstSetup()
            NotDriving(show)
        }
    }
}

/** Texts with the arrival time: agreed to before the first one goes. */
@Composable
internal fun MainState.AskPerson() {
    person?.let { p ->
        androidx.compose.material3.AlertDialog(
            onDismissRequest = { person = null },
            title = { androidx.compose.material3.Text("Text ${p.first.ifBlank { p.second }}?") },
            text = { androidx.compose.material3.Text("DriveMate sends a text to ${p.second} now with your arrival time, another when that changes by 10 minutes or more, and one when you arrive. Never more than ${com.drivemate.app.routing.TripTexts.MOST}, and never where you are. Your network may charge for them. If DriveMate is closed on the way, they stop.") },
            confirmButton = { androidx.compose.material3.TextButton(onClick = { if (app.texts.allowed) startTexts() else asks.askTexts.launch(Manifest.permission.SEND_SMS) }) { androidx.compose.material3.Text("Send them") } },
            dismissButton = { androidx.compose.material3.TextButton(onClick = { person = null }) { androidx.compose.material3.Text("Cancel") } },
        )
    }
}

/** What another app sent: a route, a hazard, or words to search for. */
@Composable
internal fun MainState.SharedText() {
    val gpsState by gps.state.collectAsState()
    val drive by routing.drive.collectAsState()
    val v by settings.values.collectAsState()
    val came by activity.shared.collectAsState()
    came?.takeIf { (gpsState.estimate?.speedMps ?: 0.0) < 2.0 }?.let { text ->
        val hazard = remember(text) { com.drivemate.app.routing.SharedHazards.read(text, System.currentTimeMillis()) }
        val route = remember(text) { com.drivemate.app.data.SavedRoute.read(text) }
        if (route != null) androidx.compose.material3.AlertDialog(
            onDismissRequest = { activity.shared.value = null },
            title = { androidx.compose.material3.Text("Keep this route?") },
            text = { androidx.compose.material3.Text("${route.name}, to ${route.to.name}" + (if (route.stops.isEmpty()) "" else " with ${route.stops.size} on the way") + ". It goes under Trips.") },
            confirmButton = { androidx.compose.material3.TextButton(onClick = { app.book.save(route); if (drive == null) activity.opened.value = route; activity.shared.value = null }) { androidx.compose.material3.Text("Keep it") } },
            dismissButton = { androidx.compose.material3.TextButton(onClick = { activity.shared.value = null }) { androidx.compose.material3.Text("No") } },
        ) else if (hazard != null) androidx.compose.material3.AlertDialog(
            onDismissRequest = { activity.shared.value = null },
            title = { androidx.compose.material3.Text("Be warned of this?") },
            text = { androidx.compose.material3.Text("${com.drivemate.app.routing.SharedHazards.words(hazard, System.currentTimeMillis())}.\n\nDriveMate will say so when it is ahead of you. It is one person's word: routes stay as they are. It goes by itself when it is likely to be over.") },
            confirmButton = { androidx.compose.material3.TextButton(onClick = { app.friends.add(hazard); activity.shared.value = null }) { androidx.compose.material3.Text("Yes") } },
            dismissButton = { androidx.compose.material3.TextButton(onClick = { activity.shared.value = null }) { androidx.compose.material3.Text("No") } },
        ) else LaunchedEffect(text) {
            activity.shared.value = null
            if (text.contains("DriveMate hazard:")) android.widget.Toast.makeText(activity, "That hazard is over by now, or the message is not whole", android.widget.Toast.LENGTH_LONG).show()
            else if (drive == null && v.setupDone) { said = text.lineSequence().first { it.isNotBlank() }.trim().take(80); screen = Screen.Search }
        }
    }
}

/** The map of the phone's screen. */
@Composable
internal fun MainState.MapHere(m: Modifier, cy: Float, keep: FloatArray) = DriveMap(app.phoneMap, look = LocalDmColors.current.map, centerY = cy, modifier = m, keepClear = keep)

/** The files for planning and searching without a signal: how it stands with them, and the button to get them. */
@Composable
internal fun MainState.OfflineFiles() {
    val v by settings.values.collectAsState()
    val coreState by routing.core.state.collectAsState()
    val searchState by routing.searchData.state.collectAsState()
    OfflineDataCard(
        coreState, searchState, routing.core.onWifi(), { mobile -> routing.download(mobile && !v.wifiOnly) },
        sizeBytes = routing.core.sizeBytes() + routing.searchData.sizeBytes(),
        onDelete = { routing.deleteOffline() },
        onStop = routing::stopDownload,
    )
}

@Composable
internal fun MainState.FirstSetup() {
    val v by settings.values.collectAsState()
    androidx.compose.material3.AlertDialog(
        onDismissRequest = { settings.update { it.copy(setupDone = true) } },
        title = { androidx.compose.material3.Text("Set up DriveMate") },
        text = {
            androidx.compose.foundation.layout.Column {
                androidx.compose.material3.Text("Choose voice guidance. Allow location on Home, then download the UK routing and search files. Detailed maps are in Settings, under Offline Maps & System. Online keys are optional.")
                androidx.compose.material3.Text("How much on the screen while you drive?", fontWeight = androidx.compose.ui.text.font.FontWeight.Bold)
                com.drivemate.app.ui.StyleChoice(v, settings::update)
                androidx.compose.material3.TextButton(onClick = { settings.update { it.copy(voice = !it.voice) } }) {
                    androidx.compose.material3.Text(if (v.voice) "Spoken directions on" else "Spoken directions off")
                }
            }
        },
        confirmButton = {
            androidx.compose.material3.TextButton(onClick = {
                settings.update { it.copy(setupDone = true) }
                if (!allowed) asks.ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION,
                    Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
            }) { androidx.compose.material3.Text("Continue") }
        },
        dismissButton = {
            androidx.compose.material3.TextButton(onClick = { settings.update { it.copy(setupDone = true) } }) {
                androidx.compose.material3.Text("Skip setup")
            }
        },
    )
}

/** What is drawn on the map. */
@Composable
internal fun MainState.MapLayers(onClose: () -> Unit) {
    val v by settings.values.collectAsState()
    androidx.compose.material3.AlertDialog(
        onDismissRequest = onClose,
        title = { androidx.compose.material3.Text("On the map") },
        text = { com.drivemate.app.ui.LayerToggles(v, settings::update) },
        confirmButton = { androidx.compose.material3.TextButton(onClick = onClose) { androidx.compose.material3.Text("Done") } },
    )
}

/** A place on the map that was pressed and held: to keep under an address, or as an end of an average-speed stretch. */
@Composable
internal fun MainState.SavePoint(point: DoubleArray, onClose: () -> Unit) {
    val v by settings.values.collectAsState()
    var address by remember(point) { mutableStateOf("") }
    androidx.compose.material3.AlertDialog(
        onDismissRequest = onClose,
        title = { androidx.compose.material3.Text("Save this map point") },
        text = {
            androidx.compose.foundation.layout.Column {
                androidx.compose.material3.OutlinedTextField(value = address, onValueChange = { address = it.take(120) },
                label = { androidx.compose.material3.Text("House number, street and town") }, singleLine = true)
                if (address.isBlank()) {
                    val end = v.sectionFrom != null && v.sectionTo == null
                    androidx.compose.material3.TextButton(onClick = {
                        val p = SavedPlace("Section", "", point[0], point[1])
                        settings.update { if (end) it.copy(sectionTo = p) else it.copy(sectionFrom = p, sectionTo = null) }
                        onClose()
                        android.widget.Toast.makeText(activity, if (end) "Section saved for your next drive"
                            else "Press and hold the end point next", android.widget.Toast.LENGTH_LONG).show()
                    }) {
                        androidx.compose.material3.Text(when {
                            end -> "End average-speed section here"
                            v.sectionTo != null -> "Replace section starting here"
                            else -> "Start average-speed section here"
                        })
                    }
                }
            }
        },
        confirmButton = {
            androidx.compose.material3.TextButton(enabled = address.isNotBlank(), onClick = {
                val p = SavedPlace(address.trim(), "Saved map point", point[0], point[1])
                settings.update { it.copy(addresses = listOf(p) + it.addresses.filterNot { a -> a.name.equals(p.name, true) }) }
                onClose()
            }) { androidx.compose.material3.Text("Save address") }
        },
        dismissButton = {
            androidx.compose.material3.TextButton(onClick = onClose) { androidx.compose.material3.Text("Cancel") }
        },
    )
}

/** Home and what it leads to. */
@Composable
private fun MainState.NotDriving(show: com.drivemate.app.ui.DriveShow) {
    var layers by remember { mutableStateOf(false) }
    if (layers) MapLayers { layers = false }
    var pin by remember { mutableStateOf<DoubleArray?>(null) }
    pin?.let { SavePoint(it) { pin = null } }
    BackHandler(enabled = screen != Screen.Home && screen != Screen.Free) { if (screen == Screen.AddStop || screen == Screen.PickStart) screen = Screen.Preview else goHome() }
    when (screen) {
        Screen.Home -> HomePlace({ layers = true }) { pin = it }
        Screen.Search, Screen.SetHome, Screen.SetWork, Screen.AddStop, Screen.PickStart -> Searching()
        Screen.Walk -> Walking()
        Screen.Trips -> Trips()
        Screen.Replay -> Replays()
        Screen.Dashcam -> Videos()
        Screen.Review -> Review()
        Screen.Preview -> Preview()
        Screen.Nearby -> Nearby()
        Screen.Free -> FreeDriving(show)
        Screen.Settings -> AllSettings()
    }
}
