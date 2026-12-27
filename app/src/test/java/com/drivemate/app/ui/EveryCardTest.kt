package com.drivemate.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.location.GpsSource
import com.drivemate.app.map.MapPacks
import com.drivemate.app.map.MapPacks.Status
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.search.SearchData
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.update.MapUpdates
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.ParameterizedRobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The download, map, update, GPS and road-check cards: every button in every state they can be in. */
@RunWith(ParameterizedRobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class EveryCardTest(private val name: String) {
    private val look = Look.valueOf(name)
    @get:Rule(order = 0) val phone = look.phone()
    @get:Rule(order = 1) val rule = createComposeRule()
    private val did = mutableListOf<String>()

    private fun show(content: @Composable () -> Unit) {
        rule.setContent {
            DriveMateTheme(if (look.night) ThemeChoice.Night else ThemeChoice.Day) {
                Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) { content() }
            }
        }
        rule.waitForIdle()
    }
    private fun press(text: String, which: Int = 0) { rule.onAllNodesWithText(text)[which].performScrollTo().assertIsDisplayed().performClick(); rule.waitForIdle() }
    private fun fits(what: String) {
        score("$name: $what: no cut-off text") { rule.cutTexts(scrolls = true).let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        score("$name: $what: buttons 48 dp, none over another") { rule.badButtons(scrolls = true).let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        rule.picture("card-${what.replace(' ', '-')}-$name")
    }

    private var core by mutableStateOf<CoreDownloader.State>(CoreDownloader.State.NotInstalled)
    private var search by mutableStateOf<SearchData.State>(SearchData.State.NotInstalled)
    private var driving = true

    @Test fun offline_data() {
        show { OfflineDataCard(core, search, onWifi = false, onDownload = { did += "download $it" }, sizeBytes = 2_300_000_000, onStop = { did += "stop" }, onDelete = { did += "delete"; !driving }) }
        val mb = (CoreDownloader.DOWNLOAD_BYTES + SearchData.GZ_BYTES) / 1_000_000
        score("$name: Offline data: Download now, on mobile data") { press("Download now ($mb MB)"); assertEquals(listOf("download true"), did); did.clear() }
        fits("offline data")
        score("$name: Offline data: a stopped download can be started again") {
            core = CoreDownloader.State.Failed("No answer"); rule.waitForIdle()
            rule.onNodeWithText("No answer").assertIsDisplayed(); press("Download now ($mb MB)"); assertEquals(listOf("download true"), did); did.clear()
        }
        score("$name: Offline data: a download can be stopped, the routing part and the search part") {
            core = CoreDownloader.State.Downloading(1, 2); rule.waitForIdle(); press("Stop")
            core = CoreDownloader.State.Ready(File("x")); search = SearchData.State.Downloading(1, 2); rule.waitForIdle(); press("Stop")
            assertEquals(listOf("stop", "stop"), did); did.clear()
        }
        score("$name: Offline data: Delete takes two taps, and not during a drive") {
            core = CoreDownloader.State.Ready(File("x")); search = SearchData.State.Ready(File("x")); rule.waitForIdle()
            press("Delete offline routing and search"); assertTrue(did.isEmpty())
            press("Tap again to delete (download $mb MB to get it back)"); assertEquals(listOf("delete"), did)
            rule.onNodeWithText("Stop the drive before deleting.").assertIsDisplayed()
        }
    }

    private fun pack(id: String, label: String) = MapPacks.Pack(id, label, 245_000_000, "", "", -3.0, 53.0, -2.0, 54.0)
    private var maps by mutableStateOf(MapPacks.Ui())

    @Test fun detailed_maps() {
        val packs = listOf(pack("a", "Yorkshire and the Humber"), pack("b", "London"), pack("c", "Wales"), pack("d", "Scotland"), pack("e", "North West England"), pack("f", "South East England"))
        show { MapsCard(maps, 53.5, -2.5, onRefresh = { did += "refresh" }, onDownload = { p, m -> did += "get ${p.id} $m" }, onDelete = { did += "drop ${it.id}" }) }
        score("$name: Detailed maps: Show regions") { press("Show regions"); assertEquals(listOf("refresh"), did); did.clear() }
        score("$name: Detailed maps: no list says why") { maps = MapPacks.Ui(catalogueError = "Could not get the list of maps"); rule.waitForIdle(); rule.onNodeWithText("Could not get the list of maps").assertIsDisplayed() }
        maps = MapPacks.Ui(packs, mapOf("a" to Status.NotOnPhone, "b" to Status.WaitingForWifi, "c" to Status.Downloading(50, 100), "d" to Status.Checking, "e" to Status.OnPhone, "f" to Status.Failed("The download was damaged; try again")))
        rule.waitForIdle()
        score("$name: Detailed maps: Download, Use mobile data, Stop, Stop, Delete, Download again") {
            press("Download", 0); press("Use mobile data"); press("Stop", 0); press("Stop", 1); press("Delete"); press("Tap again"); press("Download", 1)
            assertEquals(listOf("get a false", "get b true", "drop c", "drop d", "drop e", "get f false"), did); did.clear()
        }
        score("$name: Detailed maps: Delete asks first, as the offline data does") {
            press("Delete"); assertTrue("gone at one tap", did.isEmpty())
            rule.onNodeWithText("Tap again to delete this map").assertIsDisplayed()
        }
        fits("detailed maps")
    }

    private var up by mutableStateOf(MapUpdates.Ui())
    @Test fun map_updates() {
        show { MapUpdatesCard(up, "2026-12-22", { did += "check" }, { did += "whole" }) }
        score("$name: Map updates: Check for updates, Download whole, no button while it works") {
            press("Check for updates"); up = MapUpdates.Ui(askBytes = 861_000_000); rule.waitForIdle(); press("Download 861 MB"); assertEquals(listOf("check", "whole"), did)
            up = MapUpdates.Ui(doing = "Updating routes", fraction = 0.4f); rule.waitForIdle()
            assertTrue(rule.onAllNodesWithText("Check for updates").fetchSemanticsNodes().isEmpty())
            rule.onNodeWithText("Updating routes · 40%").assertIsDisplayed()
        }
        fits("map updates")
    }

    private var gps by mutableStateOf(GpsSource.State(running = true, satellitesUsed = 3, satellitesSeen = 12))
    private var may by mutableStateOf(false)
    @Test fun gps() {
        show { GpsCard(gps, may) { did += "allow" } }
        score("$name: GPS: Allow location") { press("Allow location"); assertEquals(listOf("allow"), did) }
        score("$name: GPS: searching, found, lost") {
            may = true; rule.waitForIdle(); rule.onNodeWithText("Finding satellites… (3 of 12 in use)").assertIsDisplayed()
            gps = gps.copy(estimate = GpsFilter.Estimate(53.4, -2.2, 13.4112, 91.0, 5.0, false, 0.0), rawAccuracyM = 4.0); rule.waitForIdle()
            rule.onNodeWithText("30").assertIsDisplayed(); rule.onNodeWithText("mph  E").assertIsDisplayed()
            gps = gps.copy(estimate = gps.estimate!!.copy(coasting = true), secondsSinceFix = 7.0); rule.waitForIdle()
            rule.onNodeWithText("No signal for 7 s, estimating (±5 m)").assertIsDisplayed()
        }
        fits("gps")
    }

    private var moving by mutableStateOf(true)
    @Test fun roads_to_check() {
        show { RoadReviewCard(3, 2, moving, { did += "open" }, { did += "forget" }) }
        score("$name: Roads to check: not while moving, Check them, Forget takes two taps") {
            assertTrue(rule.onAllNodesWithText("Check them").fetchSemanticsNodes().isEmpty())
            moving = false; rule.waitForIdle(); press("Check them"); press("Forget my answers"); assertEquals(listOf("open"), did); press("Tap again to forget all")
            assertEquals(listOf("open", "forget"), did)
        }
        fits("roads to check")
    }

    @Test fun something_wrong_on_the_map() {
        show { MapMistakesCard("Stockport Road", false, 2, { did += it }, { did += "undo" }, { did += "send" }, { did += "clear" }) }
        score("$name: Something wrong: every kind, Undo, Send, Clear") {
            for (k in com.drivemate.app.data.MapMistakes.KINDS) press(k)
            press("Undo"); press("Send"); press("Clear"); press("Tap again to clear")
            assertEquals(com.drivemate.app.data.MapMistakes.KINDS + listOf("undo", "send", "clear"), did)
        }
        fits("something wrong")
    }

    companion object {
        @JvmStatic @ParameterizedRobolectricTestRunner.Parameters(name = "{0}") fun looks() = Look.entries.map { arrayOf(it.name) }
    }
}
