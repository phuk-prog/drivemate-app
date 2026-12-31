package com.drivemate.app.online

import com.drivemate.app.ui.ScreenTestApp
import com.sun.net.httpserver.HttpServer
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.InetSocketAddress
import java.nio.ByteBuffer
import java.nio.ByteOrder
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Live traffic with a stand-in for TomTom that answers in its documented formats. No key and no internet are used. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class LiveTrafficTest {
    private val asked = java.util.Collections.synchronizedList(mutableListOf<String>())
    private var answer: (String) -> Pair<Int, ByteArray> = { 200 to "{}".toByteArray() }
    private lateinit var server: HttpServer
    private lateinit var tomtom: TomTom

    @Before fun start() {
        server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            asked += x.requestURI.toString()
            val (code, body) = answer(x.requestURI.toString())
            x.sendResponseHeaders(code, if (body.isEmpty()) -1 else body.size.toLong())
            x.responseBody.use { it.write(body) }
        }
        server.start()
        tomtom = TomTom("test-only", "http://127.0.0.1:${server.address.port}")
    }

    @After fun stop() = server.stop(0)

    // One stopped road straight across a tile, as a vector tile.
    private fun tile(): ByteArray {
        fun ByteArrayOutputStream.num(v: Int) { var x = v; while (x >= 128) { write(x and 127 or 128); x = x ushr 7 }; write(x) }
        fun ByteArrayOutputStream.put(f: Int, b: ByteArray) { num(f shl 3 or 2); num(b.size); write(b) }
        fun bytes(f: ByteArrayOutputStream.() -> Unit) = ByteArrayOutputStream().apply(f).toByteArray()
        val road = bytes {
            num(24); num(2)
            put(2, bytes { num(0); num(0) })
            put(4, bytes { listOf(9, 0, 4096, 10, 8192, 0).forEach { num(it) } })
        }
        return bytes { put(3, bytes {
            put(1, "Traffic flow".toByteArray()); put(2, road); put(3, "traffic_level".toByteArray())
            put(4, bytes { num(25); write(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putDouble(0.1).array()) })
            num(40); num(4096); num(120); num(2)
        }) }
    }

    @Test fun roads_are_fetched_once_kept_fresh_and_never_shown_old() {
        var clock = 0L
        answer = { 200 to tile() }
        val roads = RoadTraffic({ clock }, tomtom::roadTraffic)
        val first = roads.refresh(53.41, -2.20)
        assertEquals("nine tiles, one stopped road in each", 9 * 7, first.size)
        assertEquals("stopped", 2.0, first[0], 0.0)
        assertEquals(9, asked.size)
        assertTrue(asked[0], asked[0].startsWith("/traffic/map/4/tile/flow/relative/13/4045/2652.pbf?key="))
        clock += 60_000
        roads.refresh(53.41, -2.20)
        assertEquals("nothing is fetched again within the time", 9, asked.size)
        clock += 60_000
        roads.refresh(53.41, -2.20 + 0.044) // one tile east
        assertEquals("only the new column", 12, asked.size)
        // No signal: the last colours stay a while, then go.
        answer = { 500 to ByteArray(0) }
        clock += 200_000
        assertEquals(9 * 7, roads.refresh(53.41, -2.156).size)
        clock += 600_000
        assertEquals(0, roads.refresh(53.41, -2.156).size)
    }

    @Test fun a_refused_key_is_not_asked_again_and_again() {
        var clock = 0L
        answer = { 403 to ByteArray(0) }
        val roads = RoadTraffic({ clock }, tomtom::roadTraffic)
        repeat(5) { assertEquals(0, roads.refresh(53.41, -2.20).size); clock += 20_000 }
        assertEquals(1, asked.size)
    }

    @Test fun trouble_ahead_is_placed_on_the_route() {
        // 5 km of road going east; a crash at 2 km on our side, one the other way, and a closed road elsewhere.
        val step = 100 / (111_320 * Math.cos(Math.toRadians(53.41)))
        fun east(a: Int, b: Int, lat: Double = 53.41) = (a..b).joinToString(",") { "[${-2.2 + it * step},$lat]" }
        val back = (25 downTo 20).joinToString(",") { "[${-2.2 + it * step},53.41008]" }
        fun one(points: String, category: Int, delay: String) =
            """{"type":"Feature","geometry":{"type":"LineString","coordinates":[$points]},"properties":{"iconCategory":$category,"delay":$delay}}"""
        answer = { 200 to """{"incidents":[${one(east(20, 24, 53.40995), 1, "240")},${one(back, 1, "300")},${one(east(1, 9, 53.42), 8, "null")},
            {"type":"Feature","geometry":{"type":"Point","coordinates":[-2.3,53.5]},"properties":{"iconCategory":9}}]}""".toByteArray() }
        val list = tomtom.incidents(53.40, -2.21, 53.42, -2.12)
        assertEquals(4, list.size)
        assertTrue(asked[0], asked[0].contains("bbox=-2.21000,53.40000,-2.12000,53.42000"))
        val route = DoubleArray(102) { if (it % 2 == 0) 53.41 else -2.2 + it / 2 * step }
        val laid = TrafficLayer.layIncidents(route, list)
        assertEquals("only the crash on our side", 5, laid.size)
        assertArrayEquals(doubleArrayOf(2000.0, 2400.0, 2.0, 0.0, 240.0), laid, 15.0)
    }

    @Test fun the_key_test_says_what_the_key_can_do() {
        fun sections(vararg types: String) = """{"routes":[{"sections":[${types.joinToString(",") { """{"sectionType":"$it"}""" }}]}]}""".toByteArray()
        answer = { u ->
            when {
                u.contains("search") -> 200 to """{"results":[]}""".toByteArray()
                u.contains("tile") -> 200 to tile()
                u.contains("incidentDetails") -> 200 to """{"incidents":[]}""".toByteArray()
                u.contains("speedLimit") -> 200 to sections("SPEED_LIMIT")
                u.contains("sectionType=lanes") -> 400 to ByteArray(0)
                else -> 200 to sections("TRAFFIC")
            }
        }
        assertEquals("Works for: search, traffic on roads, crashes and closures, route traffic, speed limits. Not with this key: lanes.", tomtom.test())
        answer = { 403 to ByteArray(0) }
        assertThrows(IOException::class.java) { tomtom.test() }
    }
}
