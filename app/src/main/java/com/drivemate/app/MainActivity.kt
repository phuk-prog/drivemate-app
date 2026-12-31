package com.drivemate.app

import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import kotlinx.coroutines.withContext
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private val app get() = application as DriveMateApp
    private val routing get() = app.routing
    private val settings get() = app.settings

    override fun onStart() {
        super.onStart()
        app.onScreen.value = true
        app.sunlight.onScreen(true)
        app.resumeTrip()
        // Notifications may have been turned on since: what could not be shown then is due now.
        app.scope.launch(Dispatchers.IO) { PayLater.due(app); TripAlarm.schedule(app) }
        // Back from Android's settings, where the driver may have allowed the music.
        if (settings.values.value.musicStrip && routing.drive.value != null) app.music.start()
        if (routing.drive.value != null) app.quietDrive.begin(settings.values.value.quietDrive)
    }

    /** The arrival time as a line of words, to whom the driver picks. No place is in it. */
    internal fun shareArrival() {
        val text = app.arrivalWords() ?: return
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, text), "Send my arrival time"))
    }

    /** A route to show, as soon as the car stands still and no drive is on: from a file, or from a "time to leave". */
    internal val opened = kotlinx.coroutines.flow.MutableStateFlow<com.drivemate.app.data.SavedRoute?>(null)

    /** Reads a GPX file that the driver picked or shared, keeps its route and shows it. */
    internal fun readGpx(uri: android.net.Uri) {
        app.scope.launch {
            val r = withContext(Dispatchers.IO) {
                runCatching {
                    val name = contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }.orEmpty()
                    contentResolver.openInputStream(uri)?.use { com.drivemate.app.location.GpxRoute.read(it, name) }
                }.getOrNull()
            }
            if (r == null) android.widget.Toast.makeText(app, "There is no route in that file that DriveMate can read", android.widget.Toast.LENGTH_LONG).show()
            else {
                app.book.save(r)
                opened.value = r
            }
        }
    }

    internal fun sendRoute(r: com.drivemate.app.data.SavedRoute) =
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, r.text()), "Send this route"))

    internal fun sendGpx(r: com.drivemate.app.data.SavedRoute) {
        runCatching {
            val dir = java.io.File(filesDir, com.drivemate.app.location.TraceRecorder.DIR).apply { mkdirs() }
            val file = java.io.File(dir, "route-${r.name.filter { it.isLetterOrDigit() || it == ' ' }.trim().take(40).ifBlank { "DriveMate" }}.gpx")
            file.writeText(com.drivemate.app.location.GpxRoute.write(r))
            com.drivemate.app.ui.shareFile(this, file, "application/gpx+xml", "Send this route")
        }
    }

    /** Opens the phone's calendar with the drive filled in. The driver saves it there: DriveMate neither reads nor writes the calendar. */
    internal fun toCalendar(p: com.drivemate.app.data.PlannedDrive) {
        val e = android.provider.CalendarContract.Events.CONTENT_URI
        runCatching {
            startActivity(
                android.content.Intent(android.content.Intent.ACTION_INSERT, e)
                    .putExtra(android.provider.CalendarContract.Events.TITLE, "Drive to ${p.route.to.name}")
                    .putExtra(android.provider.CalendarContract.Events.EVENT_LOCATION, listOf(p.route.to.name, p.route.to.area).filter { it.isNotBlank() }.joinToString(", "))
                    .putExtra(android.provider.CalendarContract.EXTRA_EVENT_BEGIN_TIME, p.leaveMs)
                    .putExtra(android.provider.CalendarContract.EXTRA_EVENT_END_TIME, p.arriveMs ?: (p.leaveMs + 60 * 60_000L)),
            )
        }.onFailure { android.widget.Toast.makeText(this, "No calendar app on this phone", android.widget.Toast.LENGTH_LONG).show() }
    }

    /** The widget was tapped with nothing planned: the search is what is wanted. */
    internal val asksSearch = kotlinx.coroutines.flow.MutableStateFlow(false)
    /** The way back to the car, from the icon's menu. */
    internal val asksCar = kotlinx.coroutines.flow.MutableStateFlow(false)

    /** Text shared to DriveMate from another app, not looked at yet. */
    internal val shared = kotlinx.coroutines.flow.MutableStateFlow<String?>(null)

    private fun take(i: android.content.Intent?) {
        if (i == null) return
        i.getStringExtra(TripAlarm.PLAN)?.let { id -> opened.value = app.book.all.value.planned.firstOrNull { it.id == id }?.route }
        i.getStringExtra(Shortcuts.GO)?.let { what ->
            if (what == Shortcuts.CAR) { asksCar.value = true; return }
            val to = Shortcuts.place(settings.values.value, what)
            if (to != null) opened.value = com.drivemate.app.data.SavedRoute(to.name, null, emptyList(), to) else asksSearch.value = true
            return
        }
        com.drivemate.app.data.NavAsk.read(i)?.let { a ->
            if (a.place != null) opened.value = com.drivemate.app.data.SavedRoute(a.place.name, null, emptyList(), a.place) else shared.value = a.words
            return
        }
        if (i.type == "application/gpx+xml") {
            val file = if (i.action == android.content.Intent.ACTION_VIEW) i.data else i.getParcelableExtra(android.content.Intent.EXTRA_STREAM, android.net.Uri::class.java)
            file?.let(::readGpx)
        }
        if (i.action != android.content.Intent.ACTION_SEND || i.type != "text/plain") return
        shared.value = i.getStringExtra(android.content.Intent.EXTRA_TEXT)?.take(8000)?.takeIf { it.isNotBlank() }
    }

    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        take(intent)
    }

    /** What was marked last, to whom the driver picks. The place is in it: that is the point of it. */
    internal fun sendHazard() {
        val text = app.hazardWords() ?: return
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, text), "Send this hazard"))
    }

    /** The name and number behind a contact the driver picked. Android lends just that one: DriveMate cannot read the others. */
    internal fun personAt(uri: android.net.Uri): Pair<String, String>? = runCatching {
        val phone = android.provider.ContactsContract.CommonDataKinds.Phone.NUMBER
        contentResolver.query(uri, arrayOf(android.provider.ContactsContract.CommonDataKinds.Phone.DISPLAY_NAME, phone), null, null, null)?.use { c -> if (c.moveToFirst()) c.getString(0).orEmpty() to c.getString(1).orEmpty() else null }
    }.getOrNull()?.takeIf { it.second.isNotBlank() }

    override fun onStop() {
        (application as DriveMateApp).onScreen.value = false
        app.sunlight.onScreen(false)
        super.onStop()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        if (savedInstanceState == null) take(intent)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContent { MainWindow(this) }
    }
}
