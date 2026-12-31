package com.drivemate.app.update

import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.map.MapPacks
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.ui.ScreenTestApp
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.io.IOException
import java.io.InputStream

/** A phone with last week's map of a corner of Oldham gets this week's (real data, see resources/update/README.md). */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class MapUpdatesTest {
    private val app = RuntimeEnvironment.getApplication()
    private val scope = CoroutineScope(Dispatchers.Unconfined)
    private val asked = mutableListOf<String>()
    private var driving = false
    private var reopened = 0
    private var damage = ""

    private fun resource(name: String) = File(javaClass.classLoader!!.getResource("update/$name")!!.path)

    private fun open(url: String): InputStream {
        val name = url.substringAfterLast('/')
        asked += name
        val bytes = resource("new/$name").readBytes()
        if (name == damage) bytes[bytes.size / 2] = (bytes[bytes.size / 2] + 1).toByte()
        return bytes.inputStream()
    }

    private lateinit var core: CoreDownloader
    private lateinit var packs: MapPacks

    @Before fun lastWeek() {
        File(app.filesDir, "routing").deleteRecursively()
        File(app.filesDir, "maps").deleteRecursively()
        val old = File(app.filesDir, "routing/map-2026-12-14").apply { mkdirs() }
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) resource("old/$n").copyTo(File(old, n))
        File(old, CoreDownloader.MARKER).writeText("x")
        File(app.filesDir, "routing/current.txt").writeText("map-2026-12-14")
        resource("old/north-west-england.pmtiles").copyTo(File(app.filesDir, "maps/north-west-england.pmtiles"))
        core = CoreDownloader(app, ::open)
        packs = MapPacks(app, scope) {}
    }

    private fun updates(source: (String) -> InputStream = ::open) =
        MapUpdates(scope, core, packs, { driving }, { true }, { reopened++ }, source)

    private fun wanted(file: String): String =
        JSONObject(resource("new/routing.json").readText()).getJSONArray("files").let { a -> (0 until a.length()).map(a::getJSONObject) }
            .first { it.getString("name") == file }.getString("sha256")

    @Test fun only_what_changed_is_fetched_and_the_result_is_the_published_map() {
        val u = updates()
        runBlocking { u.run(whole = false) }
        assertNull(u.ui.value.problem)
        assertEquals("2026-12-22", core.mapDate)
        assertEquals(wanted("uk.dmcore"), core.sha256(core.coreFile))
        assertEquals(wanted("uk.dmcore.ways"), core.sha256(File(core.folder, "uk.dmcore.ways")))
        assertTrue("the cameras come with the roads", File(core.folder, "uk-cameras.tsv").exists())
        assertEquals(packs.ui.value.packs.single().sha256, core.sha256(packs.file("north-west-england")))
        assertFalse("no whole file", asked.any { it == "uk.dmcore.000.gz" || it.endsWith(".pmtiles") })
        assertEquals("last week's stay as the way back", listOf("map-2026-12-14", "map-2026-12-22"), folders())
        assertEquals(1, reopened)
        // It still plans a route.
        RoutingCore.open(core.coreFile.path).use { c ->
            WayDetails.open(File(core.folder, "uk.dmcore.ways").path).use { w ->
                Planner.plan(c, w, 53.517, -2.105, 53.526, -2.088, Double.NaN, 0).use { assertTrue(it.options.isNotEmpty()) }
            }
        }
        // A phone that starts again finds the new map, and has nothing more to fetch.
        assertEquals("2026-12-22", CoreDownloader(app).mapDate)
        asked.clear()
        runBlocking { u.run(whole = false) }
        assertEquals(listOf("routing.json", "map-packs.json"), asked.filterNot { it.endsWith(".sig") })
        assertEquals(0L, u.ui.value.askBytes)
    }

    @Test fun a_damaged_update_leaves_the_old_map_working() {
        damage = "uk.dmcore.delta"
        val u = updates()
        runBlocking { u.run(whole = false) }
        assertNotNull(u.ui.value.problem)
        assertEquals("2026-12-14", core.mapDate)
        damage = ""
        runBlocking { u.run(whole = false) }
        assertEquals("2026-12-22", core.mapDate)
    }

    @Test fun a_drive_stops_it_and_it_carries_on_afterwards() {
        val u = updates { url -> open(url).also { if (url.endsWith("uk.dmcore.delta")) driving = true } }
        runBlocking { u.run(whole = false) }
        assertEquals("2026-12-14", core.mapDate)
        assertEquals(0, reopened)
        driving = false
        asked.clear()
        runBlocking { updates().run(whole = false) }
        assertEquals("2026-12-22", core.mapDate)
        assertFalse("not fetched twice", "uk.dmcore.delta" in asked)
    }

    @Test fun a_map_too_old_for_small_updates_is_asked_about_first() {
        File(core.folder, "uk.dmcore").appendBytes(byteArrayOf(1)) // not a file the steps know
        val u = updates()
        runBlocking { u.run(whole = false) }
        assertEquals("2026-12-14", core.mapDate)
        assertTrue(u.ui.value.askBytes > 100_000)
        runBlocking { u.run(whole = true) }
        assertEquals("2026-12-22", core.mapDate)
        assertEquals(wanted("uk.dmcore"), core.sha256(core.coreFile))
        assertEquals(0L, u.ui.value.askBytes)
    }

    @Test fun with_no_signal_nothing_breaks() {
        val u = updates { throw IOException("No connection") }
        runBlocking { u.run(whole = false) }
        assertEquals("No connection", u.ui.value.problem)
        assertEquals("2026-12-14", core.mapDate)
    }

    /** This week's list with a small file that only newer apps know. */
    private fun withExtra(text: ByteArray, broken: Boolean = false): (String) -> InputStream = { url ->
        fun sha(b: ByteArray) = java.security.MessageDigest.getInstance("SHA-256").digest(b).joinToString("") { "%02x".format(it) }
        when {
            url.endsWith("uk-timed.tsv.000.gz") -> { asked += "uk-timed.tsv.000.gz"; if (broken) throw IOException("No connection") else text.inputStream() }
            url.endsWith("routing.json") -> JSONObject(open(url).readBytes().decodeToString()).apply {
                val part = JSONObject().put("name", "uk-timed.tsv.000.gz").put("bytes", text.size).put("raw", text.size).put("sha256", sha(text))
                put("optional", org.json.JSONArray().put(JSONObject().put("name", "uk-timed.tsv").put("bytes", text.size).put("sha256", sha(text)).put("parts", org.json.JSONArray().put(part))))
            }.toString().byteInputStream()
            else -> open(url)
        }
    }

    @Test fun roads_open_only_at_times_come_in_a_file_of_their_own() {
        val text = "V\t1\t20800\n".toByteArray()
        core = CoreDownloader(app, withExtra(text))
        runBlocking { updates(withExtra(text)).run(whole = false) }
        assertEquals("2026-12-22", core.mapDate)
        assertEquals("V\t1\t20800\n", File(core.folder, "uk-timed.tsv").readText())
        RoutingCore.open(core.coreFile.path).close()
        val opened = reopened
        asked.clear()
        runBlocking { updates(withExtra(text)).run(whole = false) }
        assertFalse("not again", "uk-timed.tsv.000.gz" in asked)
        assertEquals(opened, reopened)
    }

    @Test fun without_that_file_the_map_is_as_it_was() {
        core = CoreDownloader(app, withExtra(ByteArray(10), broken = true))
        val u = updates(withExtra(ByteArray(10), broken = true))
        runBlocking { u.run(whole = false) }
        assertNull(u.ui.value.problem)
        assertEquals("2026-12-22", core.mapDate)
        assertFalse(File(core.folder, "uk-timed.tsv").exists())
    }

    private fun folders() = File(app.filesDir, "routing").listFiles()!!.filter { it.isDirectory }.map { it.name }.sorted()

    @Test fun a_new_map_that_does_not_work_is_never_used() {
        core.tryOut = { throw IOException("No route") }
        val u = updates()
        runBlocking { u.run(whole = false) }
        assertTrue(u.ui.value.problem!!, "you keep the one you have" in u.ui.value.problem!!)
        assertEquals("2026-12-14", core.mapDate)
        assertEquals(listOf("map-2026-12-14"), folders())
        asked.clear()
        runBlocking { u.run(whole = false) }
        assertFalse("not fetched again", "uk.dmcore.delta" in asked)
        assertEquals("2026-12-14", CoreDownloader(app).mapDate)
    }

    @Test fun a_new_map_that_takes_the_app_down_is_left_for_the_one_before() {
        runBlocking { updates().run(whole = false) }
        CoreDownloader(app).opening() // and the app dies
        CoreDownloader(app).opening()
        assertEquals("twice can be chance", "2026-12-22", CoreDownloader(app).mapDate)
        CoreDownloader(app).opening()
        val c = CoreDownloader(app)
        assertEquals("2026-12-14", c.mapDate)
        assertTrue(c.installed() && c.isBad("map-2026-12-22"))
        assertEquals(listOf("map-2026-12-14"), folders())
    }

    @Test fun a_map_that_has_planned_a_route_stays() {
        runBlocking { updates().run(whole = false) }
        val c = CoreDownloader(app)
        c.opening(); c.works()
        repeat(5) { CoreDownloader(app).opening() }
        assertEquals("2026-12-22", CoreDownloader(app).mapDate)
    }

    @Test fun half_a_map_after_a_power_cut() {
        runBlocking { updates().run(whole = false) }
        File(core.folder, "uk.dmcore.ways").delete()
        assertEquals("2026-12-14", CoreDownloader(app).mapDate)
    }

    @Test fun the_driver_can_go_back() {
        val u = updates()
        assertFalse("nothing to go back to", u.goBack())
        runBlocking { u.run(whole = false) }
        assertEquals("2026-12-14", core.previousDate)
        driving = true
        assertFalse("not in a drive", u.goBack())
        driving = false
        assertTrue(u.goBack())
        assertEquals("2026-12-14", core.mapDate)
        assertEquals("", core.previousDate)
        assertEquals(2, reopened)
        RoutingCore.open(core.coreFile.path).close()
    }

    @Test fun a_file_that_is_no_map_is_known() {
        assertTrue(MapPacks.opens(packs.file("north-west-england")))
        assertFalse(MapPacks.opens(core.coreFile))
    }

    @Test fun steps_join_up_or_are_refused() {
        fun s(from: String, to: String, bytes: Long = 1) = Step("a", from, to, "", bytes, "")
        val steps = listOf(s("2", "3"), s("1", "2"), s("3", "4", 60))
        assertEquals(listOf("1", "2"), Step.path(steps, "a", "1", "3", 100)!!.map { it.from })
        assertEquals(emptyList<Step>(), Step.path(steps, "a", "3", "3", 100))
        assertNull("not on the way", Step.path(steps, "a", "0", "3", 100))
        assertNull("the whole file is better", Step.path(steps, "a", "1", "4", 100))
        assertNull("round in a circle", Step.path(listOf(s("1", "2"), s("2", "1")), "a", "1", "9", 100))
    }
}
