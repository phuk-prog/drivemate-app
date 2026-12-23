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
        assertEquals("last week's files are gone", listOf("map-2026-12-22"), File(app.filesDir, "routing").listFiles()!!.filter { it.isDirectory }.map { it.name })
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
        assertEquals(listOf("routing.json", "map-packs.json"), asked)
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
