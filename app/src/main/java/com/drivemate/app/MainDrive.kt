package com.drivemate.app

import android.Manifest
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.ui.DriveScreen
import kotlinx.coroutines.launch

/** The driving screen and all that its buttons do. */
@Composable
internal fun MainState.Driving(d: com.drivemate.app.routing.DriveController, show: com.drivemate.app.ui.DriveShow) {
    val v by settings.values.collectAsState()
    val ui by d.ui.collectAsState()
    val track by app.music.track.collectAsState()
    // Paused for a while: its strip gives the map the room.
    var resting by androidx.compose.runtime.remember { mutableStateOf(false) }
    androidx.compose.runtime.LaunchedEffect(track?.playing) { resting = false; if (track?.playing == false) { kotlinx.coroutines.delay(30_000); resting = true } }
    val blocked by app.blocks.all.collectAsState()
    val listening by app.control.listener.state.collectAsState()
    val carName by app.voice.car.collectAsState()
    val cam by app.dashcam.state.collectAsState()
    val told by app.texts.told.collectAsState()
    var hud by androidx.compose.runtime.saveable.rememberSaveable { mutableStateOf(false) }
    if (hud) {
        com.drivemate.app.ui.HudScreen(ui, v.hudMirrored, { on -> settings.update { it.copy(hudMirrored = on) } }) { hud = false }
        return
    }
    androidx.compose.runtime.CompositionLocalProvider(com.drivemate.app.ui.LocalDriveShow provides show) { DriveScreen(
        ui, d.destinationName, System.currentTimeMillis(), app.phoneMap,
        // All directions, warnings only, nothing, and round again.
        voiceOn = v.voice, toggleVoice = { settings.update { if (!it.voice) it.copy(voice = true, alertsOnly = false) else if (it.alertsOnly) it.copy(voice = false) else it.copy(alertsOnly = true) } },
        routePoints = d::routePoints,
        searchStops = { text -> routing.searchStops(text, ui.state?.snappedLat, ui.state?.snappedLon) },
        onAddStop = { r -> d.addStop(SavedPlace(r.name, r.area, r.lat, r.lon)) },
        onStops = d::setStops, onBestOrder = app::bestOrder,
        report = com.drivemate.app.ui.Report(wrong = app::thatWasWrong, limit = app::correctLimit, undoLimit = app::undoLimit, mark = app::markHere, send = activity::sendHazard, shared = v.shareReports && !v.offlineOnly && com.drivemate.app.online.SharedReports.address(v.reportsServer) != null), onHud = { hud = true },
        mic = if (!app.control.listener.available) null else com.drivemate.app.ui.Mic(listening == com.drivemate.app.voice.Listener.State.Listening) {
            if (app.control.listener.allowed) app.control.tap() else asks.askMic.launch(Manifest.permission.RECORD_AUDIO)
        },
        phoneOnRight = v.cars[carName.orEmpty()]?.phoneOnRight == true,
        dashcam = if (cam.on) com.drivemate.app.ui.Dashcam(cam.filming, cam.line, app.dashcam::keep) else null,
        trip = remember(d, told) {
            com.drivemate.app.ui.Trip(
                com.drivemate.app.ui.OnTheWay(
                    find = { kind ->
                        val e = d.place
                        val u = d.ui.value
                        if (e == null) emptyList() else routing.onTheWay(kind.offlineKinds, d.routePoints(), d.alongM(),
                            doubleArrayOf(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN), doubleArrayOf(u.toLat, u.toLon), d.stops(), d.avoid,
                            price = if (kind == NearbyKind.Fuel) app::fuelPence else null)
                    },
                    pence = app::fuelPence,
                    pick = { w -> d.addStop(SavedPlace(w.place.name, w.place.area, w.place.lat, w.place.lon)) },
                ),
                onShare = { activity.shareArrival() },
                textsTo = told?.let { it.name + if (it.failed) " (the last one did not go)" else "" },
                onTexts = if (!app.texts.possible) null else ({
                    runCatching { asks.pickPerson.launch(android.content.Intent(android.content.Intent.ACTION_PICK, android.provider.ContactsContract.CommonDataKinds.Phone.CONTENT_URI)) }
                    Unit
                }),
                onStopTexts = app.texts::stop,
                why = { d.why.ifEmpty { "It is the quickest way that was found." } },
                differs = if (v.layers.differs) ui.differs else emptyList(),
                quick = { com.drivemate.app.ui.QuickSettings(settings.values.collectAsState().value, settings::update) },
            )
        },
        onBlock = app::blockAhead,
        onUnblock = if (blocked.isNotEmpty()) app::undoBlock else null,
        onFaster = { yes -> if (yes) app.scope.launch { d.off { takeFaster() } } else d.stay() },
        music = track?.takeIf { v.musicStrip && !resting }?.let { t -> { com.drivemate.app.ui.MusicStrip(t, app.music::previous, app.music::toggle, app.music::next, app.music::switch) } },
        onEnd = {
            app.endDrive()
            goHome()
        },
        onParking = {
            app.endDrive()
            goHome()
            nearbyAt = NearbyAt(NearbyKind.Parking, ui.toLat, ui.toLon, "Near ${d.destinationName}")
            screen = Screen.Nearby
        },
    ) }
}
