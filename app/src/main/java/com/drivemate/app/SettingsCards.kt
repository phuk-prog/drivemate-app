package com.drivemate.app

import androidx.compose.runtime.Composable
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import com.drivemate.app.data.Settings
import com.drivemate.app.ui.MapMistakesCard
import com.drivemate.app.ui.MapUpdatesCard
import com.drivemate.app.ui.MapsCard
import kotlinx.coroutines.launch

/** Settings, Privacy: the backup, and everything that is kept on the phone, each with its own way to forget it. */
@Composable
internal fun PrivacySettings(activity: MainActivity, app: DriveMateApp, v: com.drivemate.app.data.Settings.Values) {
    val settings = app.settings
    val traces = java.io.File(activity.filesDir, com.drivemate.app.location.TraceRecorder.DIR)
    var changed by remember { mutableStateOf(0) }
    val mistakes by app.mistakes.all.collectAsState()
    val reviews by app.reviews.all.collectAsState()
    fun kept(name: String, amount: String, clear: (() -> Unit)?) = com.drivemate.app.data.PrivacyReport.Kept(name, amount, clear?.let { { it(); changed++ } })
    val drives = remember(changed) { com.drivemate.app.data.PrivacyReport.files(traces, ".csv", ".jsonl", ".json", ".gpx") }
    val times = remember(changed) { app.arrivals.read().size }
    val keys = listOf(v.tomtomKey, v.hereKey, v.highwaysKey).count { it.isNotBlank() }
    var backupSaid by remember { mutableStateOf("") }
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { to ->
        if (to != null) backupSaid = runCatching { activity.contentResolver.openOutputStream(to)!!.use { it.write(com.drivemate.app.data.Backup.write(settings, app.book).toByteArray()) } }.fold({ "Saved. Send it to your new phone, and open it there from this page" }, { "It could not be saved there" })
    }
    val bring = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { from ->
        if (from != null) {
            val text = runCatching { activity.contentResolver.openInputStream(from)!!.use { i -> String(i.readNBytes(4_000_000)) } }.getOrNull()
            backupSaid = if (text == null) "It could not be read" else com.drivemate.app.data.Backup.read(text, settings, app.book)
            TripAlarm.schedule(app)
        }
    }
    com.drivemate.app.ui.BackupCard(backupSaid, onSave = { save.launch(com.drivemate.app.data.Backup.NAME) }, onBring = { bring.launch(arrayOf("application/json", "text/plain", "application/octet-stream")) })
    com.drivemate.app.ui.PrivacyCard(
        v, settings::update,
        listOf(
            kept("Home, Work, recent and saved places", "${listOfNotNull(v.home, v.work).size + v.recents.size + v.addresses.size + v.favourites.size} places", { settings.update { it.copy(home = null, work = null, recents = emptyList(), favourites = emptyList(), addresses = emptyList(), sectionFrom = null, sectionTo = null) } }),
            kept("Your phone's contacts", if (app.contacts.allowed) "Read when you search, never kept. To stop: Android settings, Apps, DriveMate, Permissions" else "Not read", null),
            app.book.all.collectAsState().value.let { b -> kept("Saved routes and planned drives", "${b.routes.size + b.planned.size}", { b.planned.forEach { TripAlarm.cancel(activity, it) }; app.book.forgetRoutes() }) },
            app.book.all.collectAsState().value.let { b -> kept("Where you drove", if (b.past.isEmpty()) "None" else "${b.past.size} drives", app.book::forgetPast) },
            kept("Where cars were left", "${maxOf(v.carsLeft.size, if (v.parked != null) 1 else 0)}", { settings.update { it.copy(parked = null, walkTo = null, carsLeft = emptyMap()) } }),
            kept("Where you stopped at places", "${v.stoppedAt.size}", { settings.update { it.copy(stoppedAt = emptyList()) } }),
            kept("How you drive", remember(changed) { "${app.record.read().size} drives, no places" }, app.record::clear),
            kept("Crossings and zones to pay for", remember(changed) { "${PayLater.count(app)}" }, { PayLater.forget(app) }),
            kept("Hazards others sent you", "${app.friends.all.collectAsState().value.size}", app.friends::clear),
            kept("Recorded drives", if (drives.isEmpty()) "None" else "${drives.size} files, ${maxOf(1, drives.sumOf { it.length() } / 1_000_000)} MB. They hold where you were", if (app.routing.drive.value != null) null else ({ drives.forEach { it.delete() } })),
            kept("Arrival times and your pace", "$times drives, no places", { app.arrivals.clear(); settings.update { it.copy(driveRatios = emptyList()) } }),
            kept("Places you marked", "${mistakes.size}", app.mistakes::clear),
            kept("Your answers about roads", "${reviews.size}", app.reviews::forget),
            kept("Your keys", if (keys == 0) "None" else "$keys, encrypted by Android", { settings.update { it.copy(tomtomKey = "", hereKey = "", highwaysKey = "") } }),
        ),
        export = { places -> com.drivemate.app.data.PrivacyReport.export(v, traces, times, mistakes.size, reviews.size, places) },
        onSend = { text -> com.drivemate.app.ui.shareFile(activity, com.drivemate.app.data.PrivacyReport.write(activity.filesDir, text), "text/plain", "Send my data") },
    )
}

/** Settings, Offline maps: updates, mistakes on the map, roads to check, and the packs. */
@Composable
internal fun MapsSettings(
    activity: MainActivity, app: DriveMateApp, v: com.drivemate.app.data.Settings.Values, e: com.drivemate.app.engine.GpsFilter.Estimate?,
    roadHere: String, dataReady: Boolean, onReview: () -> Unit,
) {
    val settings = app.settings
    val routing = app.routing
    val mapPacks = app.mapPacks
    val packs by mapPacks.ui.collectAsState()
    val updating by app.updates.ui.collectAsState()
    if (dataReady || mapPacks.installedIds().isNotEmpty())
        MapUpdatesCard(updating, routing.core.mapDate, onCheck = { app.updates.check() }, onWhole = {
                if (v.wifiOnly && !routing.core.onWifi()) android.widget.Toast.makeText(activity, "Waiting for Wi-Fi, as set in Settings", android.widget.Toast.LENGTH_LONG).show()
                else app.updates.check(whole = true)
            },
            previousDate = routing.core.previousDate, onBack = { app.updates.goBack() })
    val mistakes by app.mistakes.all.collectAsState()
    val ctx = androidx.compose.ui.platform.LocalContext.current
    MapMistakesCard(
        road = e?.let { roadHere }, moving = (e?.speedMps ?: 0.0) > 2.0, saved = mistakes.size,
        onSave = { kind ->
            if (e != null) app.mistakes.add(com.drivemate.app.data.MapMistakes.Mistake(kind, roadHere, e.lat, e.lon,
                e.headingDeg.takeIf { !it.isNaN() }, System.currentTimeMillis(), routing.core.mapDate))
        },
        onUndo = app.mistakes::undo, onClear = app.mistakes::clear,
        onSend = {
            val send = android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain")
                .putExtra(android.content.Intent.EXTRA_TEXT, app.mistakes.text())
            ctx.startActivity(android.content.Intent.createChooser(send, "Send map mistakes"))
        },
    )
    val reviews by app.reviews.all.collectAsState()
    if (reviews.isNotEmpty()) com.drivemate.app.ui.RoadReviewCard(
        reviews.count { it.state == com.drivemate.app.data.RoadReviews.State.Waiting },
        reviews.count { it.state == com.drivemate.app.data.RoadReviews.State.Answered },
        moving = (e?.speedMps ?: 0.0) > 2.0, onOpen = onReview, onForget = app.reviews::forget,
    )
    MapsCard(packs, e?.lat, e?.lon, onRefresh = mapPacks::refresh, onDownload = { p, mobile -> mapPacks.download(p, mobile && !v.wifiOnly) }, onDelete = mapPacks::delete, wifiOnly = v.wifiOnly)
}
