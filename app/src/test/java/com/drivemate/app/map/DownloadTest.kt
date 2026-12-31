package com.drivemate.app.map

import android.os.Looper
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.search.SearchData
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.score
import com.sun.net.httpserver.HttpServer
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.InetSocketAddress
import java.security.MessageDigest
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.random.Random
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** Downloads that go wrong: cut off, damaged, stopped, and the app closed at the worst moment. A small server plays the internet. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class DownloadTest {
    private val app = RuntimeEnvironment.getApplication()
    private val whole = Random(1).nextBytes(3_000_000)
    private fun sha(b: ByteArray) = MessageDigest.getInstance("SHA-256").digest(b).joinToString("") { "%02x".format(it) }

    /** What is served, how much before the line goes dead (-1: all), and what was asked for. */
    private var served = whole
    private var cutAfter = -1
    private val asked = mutableListOf<String>()
    private lateinit var server: HttpServer
    private lateinit var packs: MapPacks
    private lateinit var pack: MapPacks.Pack
    private var opened = 0
    private val folder get() = File(app.filesDir, "maps")
    private val done get() = File(folder, "test.pmtiles")
    private val part get() = File(folder, "test.pmtiles.partial")

    @Before fun start() {
        folder.deleteRecursively()
        server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            val range = x.requestHeaders.getFirst("Range")
            asked += range ?: "all"
            val from = range?.removePrefix("bytes=")?.removeSuffix("-")?.toInt() ?: 0
            // As GitHub's store does: nothing left to send is "416 Range Not Satisfiable".
            if (from >= served.size) { x.sendResponseHeaders(416, -1); x.close(); return@createContext }
            val rest = served.copyOfRange(from, served.size)
            x.sendResponseHeaders(if (range == null) 200 else 206, rest.size.toLong())
            runCatching { x.responseBody.use { it.write(rest, 0, if (cutAfter < 0) rest.size else minOf(cutAfter, rest.size)) } }
            x.close()
        }
        server.start()
        pack = MapPacks.Pack("test", "Test", whole.size.toLong(), sha(whole), "http://127.0.0.1:${server.address.port}/test.pmtiles", -3.0, 53.0, -2.0, 54.0)
        packs = MapPacks(app, CoroutineScope(Dispatchers.Unconfined)) { opened++ }
    }
    @After fun stop() = server.stop(0)

    private fun get(p: MapPacks.Pack = pack): MapPacks.Status {
        // A finished map is told to the main thread, which is this one: it must not stand and wait.
        val job = CoroutineScope(Dispatchers.IO).launch { packs.replace(p) }
        while (!job.isCompleted) { shadowOf(Looper.getMainLooper()).idle(); Thread.sleep(2) }
        return packs.ui.value.status.getValue("test")
    }

    @Test fun a_map_cut_off_carries_on_from_where_it_stopped() = score("Detailed map: cut off, then carries on") {
        cutAfter = 1_200_000
        assertTrue(get() is MapPacks.Status.Failed)
        assertFalse(done.exists())
        val kept = part.length()
        assertTrue("some of it is kept: $kept", kept in 1_000_000..1_300_000)
        cutAfter = -1
        assertEquals(MapPacks.Status.OnPhone, get())
        assertEquals(listOf("all", "bytes=$kept-"), asked)
        assertArrayEquals(whole, done.readBytes())
    }

    @Test fun a_damaged_map_is_refused_and_can_be_fetched_again() = score("Detailed map: damaged is refused, and the map in use stays") {
        get()
        val was = done.readBytes()
        served = whole.copyOf().also { it[1_500_000] = (it[1_500_000] + 1).toByte() }
        assertEquals(MapPacks.Status.Failed("The download was damaged; try again"), get())
        assertArrayEquals("the good one is still there", was, done.readBytes())
        assertFalse(part.exists())
        served = whole
        assertEquals(MapPacks.Status.OnPhone, get())
    }

    @Test fun closed_after_the_last_byte() = score("Detailed map: app closed after the last byte, before the check") {
        folder.mkdirs()
        part.writeBytes(whole)
        val first = get()
        assertEquals("first try", MapPacks.Status.OnPhone, if (first == MapPacks.Status.OnPhone) first else get())
    }

    @Test fun a_new_edition_half_way() = score("Detailed map: the map is replaced online while half is on the phone") {
        cutAfter = 1_000_000
        get()
        val next = Random(2).nextBytes(3_100_000)
        served = next
        cutAfter = -1
        val p = pack.copy(bytes = next.size.toLong(), sha256 = sha(next))
        val first = get(p)
        assertEquals("at the second try at the latest, after $first", MapPacks.Status.OnPhone, if (first == MapPacks.Status.OnPhone) first else get(p))
        assertArrayEquals(next, done.readBytes())
    }

    // --- The routing data, in parts.

    private val parts = List(4) { Random(10 + it).nextBytes(200_000) }
    private val edition = parts.fold(ByteArray(0)) { a, b -> a + b }.let { all ->
        CoreDownloader.Edition("map-2026-12-22", "http://x/", listOf(CoreDownloader.Item("uk.dmcore", all.size.toLong(), sha(all),
            parts.mapIndexed { i, p -> CoreDownloader.Part("p$i", p.size.toLong(), p.size.toLong(), sha(p)) })), "x")
    }

    private fun core(source: (Int) -> InputStream) = CoreDownloader(app) { url -> asked += url.substringAfterLast('/'); source(url.last().digitToInt()) }
    private fun tryIt(c: CoreDownloader) = runBlocking { runCatching { c.fetchWhole(edition) }.exceptionOrNull() }

    @Test fun routing_cut_off_and_damaged() {
        File(app.filesDir, "routing").deleteRecursively()
        score("Routing data: cut off, then carries on from the last whole part") {
            assertTrue(tryIt(core { if (it == 2) throw IOException("No signal") else parts[it].inputStream() }) is IOException)
            assertFalse(CoreDownloader(app).installed())
            asked.clear()
            // A new start of the app.
            val c = core { parts[it].inputStream() }
            assertEquals(null, tryIt(c))
            assertEquals(listOf("p2", "p3"), asked)
            assertTrue(c.installed())
            assertArrayEquals(parts.reduce { a, b -> a + b }, c.coreFile.readBytes())
        }
        score("Routing data: a damaged part is refused, the old map stays") {
            val next = CoreDownloader.Edition("map-2026-12-29", "http://x/", edition.items, "x")
            val c = core { k -> (if (k == 1) parts[k].copyOf().also { it[5] = (it[5] + 1).toByte() } else parts[k]).inputStream() }
            val error = runBlocking { runCatching { c.fetchWhole(next) }.exceptionOrNull() }
            assertTrue("$error", error is IOException && "damaged" in error.message!!)
            assertEquals("2026-12-22", c.mapDate)
            assertTrue("routing works on: ${c.state.value}", c.state.value is CoreDownloader.State.Ready)
            assertTrue(c.installed())
        }
    }

    @Test fun routing_stopped_by_the_driver() = score("Routing data: stopped, then carries on") {
        File(app.filesDir, "routing").deleteRecursively()
        val started = CountDownLatch(1)
        val go = CountDownLatch(1)
        val c = core { if (it == 1) { started.countDown(); go.await(5, TimeUnit.SECONDS) }; parts[it].inputStream() }
        runBlocking {
            val job = launch(Dispatchers.IO) { c.download(true) { edition } }
            assertTrue(started.await(5, TimeUnit.SECONDS))
            job.cancel()
            go.countDown()
            job.join()
            assertEquals(CoreDownloader.State.NotInstalled, c.state.value)
            asked.clear()
            c.download(true) { edition }
        }
        assertTrue("${c.state.value}", c.state.value is CoreDownloader.State.Ready)
        assertFalse("from the start again: $asked", "p0" in asked)
    }

    @Test fun search_file_cut_off_and_damaged() = score("Search data: cut off carries on, damaged is refused") {
        val s = SearchData(app, pack.url)
        val gz = File(s.file.parentFile, "uk.dmsearch.gz.partial")
        cutAfter = 1_200_000
        runBlocking { s.download() }
        assertTrue("${s.state.value}", s.state.value is SearchData.State.Failed)
        val kept = gz.length()
        assertTrue("some of it is kept: $kept", kept in 1_000_000..1_300_000)
        cutAfter = -1
        runBlocking { s.download() } // the rest comes, but it is not the search file
        assertEquals(listOf("all", "bytes=$kept-"), asked)
        assertTrue("${s.state.value}", (s.state.value as SearchData.State.Failed).message.contains("damaged"))
        assertFalse(s.installed() || gz.exists())
    }

    @Test fun half_a_file_never_counts_as_installed() = score("Routing data: half a file is not taken for a map") {
        File(app.filesDir, "routing").deleteRecursively()
        File(app.filesDir, "routing/map-2026-12-22").mkdirs()
        File(app.filesDir, "routing/map-2026-12-22/uk.dmcore").writeBytes(parts[0])
        File(app.filesDir, "routing/current.txt").writeText("map-2026-12-22")
        assertFalse(CoreDownloader(app).installed())
    }
}
