package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.onRoot
import com.drivemate.app.data.CrashLog
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.location.TraceRecorder
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.voice.CarSound
import com.drivemate.app.voice.InCalls
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.ParameterizedRobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Every switch and button in Settings, pressed on every [Look], and what it changes. */
@RunWith(ParameterizedRobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class EverySettingTest(private val name: String) {
    private val look = Look.valueOf(name)
    @get:Rule(order = 0) val phone = look.phone()
    @get:Rule(order = 1) val rule = createComposeRule()

    private val home = SavedPlace("12 Long Meadow Lane", "Cheadle Hulme", 53.4, -2.2)
    private val full = Settings.Values(setupDone = true, home = home, work = home.copy(name = "Office"), recents = listOf(home), addresses = listOf(home),
        sectionFrom = home, sectionTo = home, tomtomKey = "test-only-1234", hereKey = "test-only-5678", driveRatios = List(9) { 1.1 })
    private var v by mutableStateOf(full)
    private var back = 0
    private var asked = 0
    private var notices: (() -> Unit)? by mutableStateOf(null)
    private val app get() = RuntimeEnvironment.getApplication()

    @Before fun files() {
        // It remembers the first test's folders, and every test has its own.
        val seen = androidx.core.content.FileProvider::class.java.getDeclaredField("sCache").apply { isAccessible = true }.get(null) as MutableMap<*, *>
        synchronized(seen) { seen.clear() }
        File(app.filesDir, TraceRecorder.DIR).mkdirs()
        File(app.filesDir, "${TraceRecorder.DIR}/${"drive"}-20261225-120000.csv").writeText("t,lat\n")
        CrashLog.file(app).apply { parentFile!!.mkdirs() }.writeText("x".repeat(3000))
    }

    /** Back to the first page, and on to [part]; its rare ones unfolded or not. */
    private fun open(part: SettingsPart, rare: Boolean = false) {
        if (rule.onAllNodesWithText("Find a setting").fetchSemanticsNodes().isEmpty()) { rule.onNodeWithContentDescription("Back").performClick(); rule.waitForIdle() }
        press(part.title)
        if (rare) press("Advanced")
    }

    private fun show(part: SettingsPart? = null) {
        rule.setContent {
            DriveMateTheme(if (look.night) ThemeChoice.Night else ThemeChoice.Day) {
                Box(Modifier.fillMaxSize()) {
                    SettingsScreen(v, onChange = { v = it(v) }, offlineCard = {}, mapsCard = {}, gpsCard = {}, testTomTom = { "TomTom works" }, testHere = { throw java.io.IOException("The key was not accepted") },
                        keyUse = "12 of 2,500", onNotices = notices, compareLanes = { say -> say("1 of 117"); "Both right 110 of 117" }, start = part, startAdvanced = part != null, onBack = { back++ })
                }
            }
        }
        rule.waitForIdle()
    }

    private fun press(text: String, which: Int = 0) {
        val n = rule.onAllNodesWithText(text)[which]
        n.performScrollTo()
        n.assertIsDisplayed()
        n.performClick()
        rule.waitForIdle()
    }

    @Test fun with_notifications_off_it_says_so_beside_what_needs_them() {
        show()
        open(SettingsPart.Voice, rare = true)
        assertEquals(0, rule.onAllNodesWithText("Turn notifications on").fetchSemanticsNodes().size)
        notices = { asked++ }; rule.waitForIdle()
        press("Turn notifications on"); assertEquals(1, asked)
        v = v.copy(payReminders = false); rule.waitForIdle()
        assertEquals("nothing needs them then", 0, rule.onAllNodesWithText("Turn notifications on").fetchSemanticsNodes().size)
    }

    @Test fun each_one_changes_what_it_says_and_nothing_else() {
        show()
        open(SettingsPart.Display, rare = true)
        score("$name: Settings: Auto, Day, Night") {
            for (t in listOf(ThemeChoice.Day, ThemeChoice.Night, ThemeChoice.Auto)) { val was = v; press(t.name); assertEquals(was.copy(theme = t), v) }
        }
        score("$name: Settings: miles or kilometres") {
            val was = v
            press("Kilometres and metres"); assertEquals(was.copy(kilometres = true), v)
            press("Miles and yards"); assertEquals(was, v)
        }
        fun both(label: String, set: (Settings.Values, Boolean) -> Settings.Values) = score("$name: Settings: $label") {
            val was = v
            val on = set(was, true) == was
            press(label); assertEquals(set(was, !on), v)
            press(label); assertEquals(was, v)
        }
        both("Hide pop-ups while driving") { x, on -> x.copy(quietDrive = on) }
        both("True black at night") { x, on -> x.copy(blackNight = on) }
        both("Stronger colours in bright sun") { x, on -> x.copy(sunTheme = on) }
        both("Less movement of the map") { x, on -> x.copy(calmMap = on) }
        score("$name: Settings: Phone is on my right") { press("Phone is on my right"); assertTrue(v.sound(null).phoneOnRight); press("Phone is on my right"); assertEquals(CarSound(), v.sound(null)) }

        open(SettingsPart.Voice, rare = true)
        score("$name: Settings: All, Brief, Mute") {
            val was = v
            press("Brief"); assertEquals(was.copy(brief = true), v)
            press("Mute"); assertFalse(v.voice)
            press("All"); assertEquals(was, v)
        }
        both("Speed camera warnings") { x, on -> x.copy(cameraWarnings = on) }
        both("Say very sharp bends") { x, on -> x.copy(sayBends = on) }
        both("Warn about ice, snow, wind, rain and fog") { x, on -> x.copy(weather = on) }
        score("$name: Settings: calls") { val was = v; press("Show and vibrate"); assertEquals(InCalls.Vibrate, v.inCalls); press("Show only"); assertEquals(was, v) }

        open(SettingsPart.Car, rare = true)
        score("$name: Settings: Sound: output, wait, fallback") {
            press("Bluetooth, like a phone call"); assertEquals(900, v.sound(null).lead)
            press("More"); assertEquals(1000, v.sound(null).lead)
            press("Automatic"); assertEquals(CarSound(), v.sound(null))
            press("Screen only, say nothing"); assertEquals(com.drivemate.app.voice.Fallback.ScreenOnly, v.sound(null).fallback)
            press("Let Android choose"); assertEquals(CarSound(), v.sound(null))
        }
        both("Pause podcasts while speaking") { x, on -> x.copy(pausePodcasts = on) }
        both("Music buttons while driving") { x, on -> x.copy(musicStrip = on) }
        both("Remember it at the end of a drive") { x, on -> x.copy(rememberCar = on) }
        both("And when the car's Bluetooth goes") { x, on -> x.copy(parkOnDisconnect = on) }

        open(SettingsPart.Navigation, rare = true)
        both("Avoid motorways") { x, on -> x.copy(avoidMotorways = on) }
        both("Avoid tolls") { x, on -> x.copy(avoidTolls = on) }
        both("Avoid ferries") { x, on -> x.copy(avoidFerries = on) }
        both("Crashes and closed roads in London") { x, on -> x.copy(londonNews = on) }
        score("$name: Settings: Clear Home, Work, recents") {
            press("Clear"); assertNull(v.home); assertEquals("Office", v.work?.name)
            press("Clear"); assertNull(v.work)
            press("Clear recent places"); assertTrue(v.recents.isEmpty() && v.addresses.size == 1)
        }
        score("$name: Settings: Start learning again") { val was = v; press("Start learning again"); assertEquals(was.copy(driveRatios = emptyList()), v) }
        // The address and the section, in that order down the page.
        score("$name: Settings: Clear address, section") {
            press("Clear"); assertTrue(v.addresses.isEmpty())
            press("Clear"); assertTrue(v.sectionFrom == null && v.sectionTo == null)
        }

        open(SettingsPart.System, rare = true)
        both("Record drives on this phone") { x, on -> x.copy(recordDrives = on) }
        score("$name: Settings: Back") { for (k in 1..2) { rule.onNodeWithContentDescription("Back").performClick(); rule.waitForIdle() }; assertEquals(1, back) }
    }

    @Test fun every_setting_can_be_found() {
        for (e in SETTINGS_INDEX) assertTrue(e.label, findSettings(e.label).any { it === e })
        assertTrue(findSettings("bluetooth").isNotEmpty() && findSettings("km").isNotEmpty() && findSettings("zzz").isEmpty())
    }

    @Test fun logs() {
        show(SettingsPart.System)
        score("$name: Settings: Share drive log, Share crash log") {
            for (b in listOf("Share latest drive log", "Share crash log")) {
                press(b)
                val sent = Shadows.shadowOf(app).nextStartedActivity ?: throw AssertionError("$b did nothing")
                assertEquals(android.content.Intent.ACTION_CHOOSER, sent.action)
            }
        }
    }

    @Test fun keys() {
        show(SettingsPart.Navigation)
        score("$name: Settings: key shown by its last four only") {
            rule.onNodeWithText("Set · ending 1234").performScrollTo().assertIsDisplayed()
            assertTrue(rule.onAllNodes(hasText("test-only-1234", substring = true)).fetchSemanticsNodes().isEmpty())
        }
        fun wait(text: String) = rule.waitUntil(5000) { rule.onAllNodesWithText(text).fetchSemanticsNodes().isNotEmpty() }
        score("$name: Settings: Test a key, good and bad") { press("Test", 0); wait("TomTom works"); press("Test", 1); wait("The key was not accepted") }
        score("$name: Settings: Paste a key") {
            val cm = app.getSystemService(android.content.ClipboardManager::class.java)
            cm.setPrimaryClip(android.content.ClipData.newPlainText("", "two words")); press("Paste", 0)
            assertEquals("test-only-1234", v.tomtomKey)
            cm.setPrimaryClip(android.content.ClipData.newPlainText("", " test-only-9999 ")); press("Paste", 0)
            assertEquals("test-only-9999", v.tomtomKey)
        }
        score("$name: Settings: Compare lanes, Send the result") {
            press("Compare"); wait("Both right 110 of 117"); press("Send the result")
            assertTrue(Shadows.shadowOf(app).nextStartedActivity != null)
        }
        score("$name: Settings: Remove a key") { press("Remove", 1); assertTrue(v.hereKey.isEmpty() && v.tomtomKey == "test-only-9999"); press("Remove", 0); assertTrue(v.tomtomKey.isEmpty()) }
    }

    @Test fun it_all_fits() = fits("settings", null)
    @Test fun display_fits() = fits("settings-display", SettingsPart.Display)
    @Test fun navigation_fits() = fits("settings-navigation", SettingsPart.Navigation)
    @Test fun voice_fits() = fits("settings-voice", SettingsPart.Voice)
    @Test fun car_fits() = fits("settings-car", SettingsPart.Car)
    @Test fun the_rare_ones_fit() = fits("advanced", SettingsPart.System)

    private fun fits(page: String, part: SettingsPart?) {
        show(part)
        score("$name: Settings: $page: no cut-off text") { rule.cutTexts(scrolls = true).let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        score("$name: Settings: $page: every button 48 dp, none over another") { rule.badButtons(scrolls = true).let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        if (look != Look.SidewaysLargeText) rule.picture("$page-$name")
        val dir = System.getenv("DM_SHOTS")
        if (dir != null && look in listOf(Look.Day, Look.Night, Look.LargestText)) File(dir, "screen-$page-$name.png").outputStream().use {
            rule.onRoot().captureToImage().asAndroidBitmap().compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it)
        }
    }

    companion object {
        @JvmStatic @ParameterizedRobolectricTestRunner.Parameters(name = "{0}") fun looks() = Look.entries.map { arrayOf(it.name) }
    }
}
