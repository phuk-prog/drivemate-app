package com.drivemate.app.whole

import android.content.Intent
import android.net.Uri
import android.view.View
import android.view.ViewGroup
import android.view.inspector.WindowInspector
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.node.RootForTest
import androidx.compose.ui.platform.AndroidUiDispatcher
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getAllSemanticsNodes
import androidx.compose.ui.semantics.getOrNull
import com.drivemate.app.DriveMateApp
import com.drivemate.app.MainActivity
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.SavedRoute
import com.drivemate.app.data.VehicleKind
import com.drivemate.app.search.SearchData
import java.io.File
import java.time.Duration
import kotlin.coroutines.ContinuationInterceptor
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.android.controller.ActivityController
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowChoreographer

/** The app as a person has it in the hand: the real start-up screen with everything behind it, pressed from one screen to the next. */
@RunWith(RobolectricTestRunner::class)
@Config(application = DriveMateApp::class, sdk = [34], qualifiers = "w412dp-h900dp-xhdpi")
class EveryScreenTest {
    private val r = RealApp()
    private val app get() = r.app
    private val out = StringBuilder()
    private var here = 53.512 to -2.100 // the GPS goes on telling this place

    private fun roots(v: View): List<RootForTest> = (if (v is RootForTest) listOf(v) else emptyList()) + ((v as? ViewGroup)?.let { g -> (0 until g.childCount).flatMap { roots(g.getChildAt(it)) } } ?: emptyList())
    /** What is on the screen now, the window on top last. */
    private fun nodes(): List<SemanticsNode> = WindowInspector.getGlobalWindowViews().flatMap(::roots).flatMap { it.semanticsOwner.getAllSemanticsNodes(mergingEnabled = true) }
    private fun words(n: SemanticsNode): String {
        val c = n.config
        return listOfNotNull(c.getOrNull(SemanticsProperties.Text)?.joinToString(" ") { it.text }, c.getOrNull(SemanticsProperties.EditableText)?.text?.let { "<$it>" }, c.getOrNull(SemanticsProperties.ContentDescription)?.joinToString(" ") { "($it)" }).joinToString(" ")
    }
    private fun asItIs() = buildString {
        for (n in nodes()) {
            val w = words(n)
            val tap = n.config.getOrNull(SemanticsActions.OnClick) != null
            if (w.isBlank() && !tap) continue
            val b = n.boundsInRoot
            append("${if (tap) "*" else " "} $w [${b.left.toInt()} ${b.top.toInt()} ${b.right.toInt()} ${b.bottom.toInt()}]\n")
        }
    }

    /**
     * Writes the screen down once it stands still. Always the same six seconds of the app's clock, with a place from the GPS in each, so that two runs
     * show the same; what is worked out on other threads has its time in between, while that clock waits.
     */
    private fun see(what: String) {
        repeat(6) {
            r.others(120)
            // Compose tells its screens of a change from one place for the whole process, which after other tests listens to a clock that is gone.
            Snapshot.sendApplyNotifications()
            r.fix(here.first, here.second, 0.0, 0.0)
        }
        Snapshot.sendApplyNotifications()
        r.others(60)
        out.append("== $what\n").append(asItIs())
    }

    private fun node(what: String): SemanticsNode = nodes().lastOrNull { it.config.getOrNull(SemanticsActions.OnClick) != null && words(it).contains(what) } ?: error("no \"$what\" to press. The last screens:\n${out.lines().takeLast(60).joinToString("\n")}")
    private fun press(what: String) { node(what).config[SemanticsActions.OnClick].action!!(); see(what) }
    private fun type(what: String) {
        nodes().last { it.config.getOrNull(SemanticsActions.SetText) != null }.config[SemanticsActions.SetText].action!!(androidx.compose.ui.text.AnnotatedString(what)); see("typed $what")
    }

    private fun back() { activity.get().onBackPressedDispatcher.onBackPressed(); see("back") }
    private fun sent(i: Intent, what: String) { activity.newIntent(i); see(what) }
    private lateinit var activity: ActivityController<MainActivity>

    /**
     * Compose has one queue for the main thread of the whole process. A test before this one may have ended with that queue waiting for a picture
     * that will never come, and then nothing on the screen would change any more: so it is told that it waits for nothing.
     */
    private fun wake() {
        val queue = AndroidUiDispatcher.Main[ContinuationInterceptor]!!
        for (f in listOf("scheduledFrameDispatch", "scheduledTrampolineDispatch")) queue.javaClass.getDeclaredField(f).apply { isAccessible = true }.setBoolean(queue, false)
    }

    /** One afternoon with the app: what is pressed must be there to press, and be there again after "back". */
    @Test fun every_screen_and_back_again() {
        wake()
        // The map asks for the next picture as soon as one is drawn: one every tenth of a second of the app's own clock, or it would never rest.
        ShadowChoreographer.setPaused(true); ShadowChoreographer.setFrameDelay(Duration.ofMillis(100))
        val dir = File(app.filesDir, "search/${SearchData.RELEASE}").apply { mkdirs() }
        File(javaClass.classLoader!!.getResource("whole/oldham.dmsearch")!!.path).copyTo(File(dir, "uk.dmsearch"), overwrite = true)
        File(dir, "installed.txt").writeText("yes")
        app.routing.download(true)
        check(r.until { app.routing.searchData.state.value is SearchData.State.Ready })
        activity = Robolectric.buildActivity(MainActivity::class.java, Intent(app, MainActivity::class.java)).create().start().postCreate(null).resume().visible()
        see("first start"); press("Continue")
        // Home, and what it opens.
        press("Map layers"); press("Hills"); press("Done"); press("Show less"); press("Show more")
        press("Settings")
        for (s in listOf("Display & Layout", "Navigation & Routing", "Voice & Alerts", "Car & Sound", "Offline Maps & System")) { press(s); back() }
        back()
        press("Trips"); back(); press("Fuel"); back(); press("Food and more"); back()
        press("Set Home"); type("Rosary"); press("Rosary Road"); press("Set Work"); type("Coal"); back()
        // A place, its preview and what can be done with it.
        press("Search"); type("Rosary"); press("Rosary Road")
        for (s in listOf("Options", "Avoid motorways", "The shortest", "Swap start", "Save this", "Parking near")) press(s)
        back(); press("Search"); type("Rosary"); press("Rosary Road"); press("Options"); press("Start from"); type("Coal"); back()
        press("On the way"); press("Add stop"); type("Coal"); press("Coal Pit Lane")
        // The drive.
        press("GO")
        val d = checkNotNull(app.routing.drive.value) { "no drive" }
        r.along(d) { it < 12 }
        here = d.place!!.let { it.lat to it.lon }
        see("on the way"); press("More"); press("Add a stop)"); back()
        app.endDrive(); see("ended by voice, say"); press("Trips"); back()
        assertTrue("how long to Home", nodes().any { words(it).contains(Regex("Home \\d+ min")) })
        press("Drive to Home"); press("GO"); press("End drive"); press("End drive")
        assertNull(app.routing.drive.value)
        press("Just drive"); press("End"); assertNull(app.free.value)
        // On foot, and what other apps send.
        app.settings.update { it.copy(parked = SavedPlace("Your car", "", 53.514, -2.102), parkedMs = System.currentTimeMillis()) }
        see("parked near by"); press("Back to the car"); back()
        val words = Intent(Intent.ACTION_SEND).setType("text/plain")
        sent(Intent(words).putExtra(Intent.EXTRA_TEXT, "Rosary Road"), "shared words"); back()
        sent(Intent(words).putExtra(Intent.EXTRA_TEXT, SavedRoute("To the shops", null, emptyList(), SavedPlace("Shops", "Oldham", 53.517, -2.105)).text()), "a shared route"); press("Keep it"); back()
        sent(Intent(Intent.ACTION_VIEW, Uri.parse("geo:53.517,-2.105?q=53.517,-2.105(A place)")), "a place from another app"); back()
        app.settings.update { it.copy(vehicle = it.vehicle.copy(kind = VehicleKind.Electric)) }; press("Charging"); back()
        assertTrue("home again", nodes().any { words(it).startsWith("Just drive") })
        // tools/check/README.md: to compare two versions, screen by screen.
        System.getenv("DM_SCREENS")?.let { File(it).writeText(out.toString().replace(Regex("\\d\\d:\\d\\d"), "TIME").replace(Regex("\\b\\d+ min"), "N min")) }
    }
}
