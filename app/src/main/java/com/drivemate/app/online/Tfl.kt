package com.drivemate.app.online

import com.drivemate.app.engine.Engine
import org.json.JSONArray
import org.json.JSONObject
import java.time.Instant

/**
 * Crashes and closed roads in London, from Transport for London, without a key ("Powered by TfL Open Data"). The whole list for London is
 * fetched, so TfL does not learn where the driver goes. Off until the driver turns it on.
 *
 * A road counts as closed only where TfL gives its line, and only the way TfL says: "Both directions", "All approaches" or "Southbound".
 * Where the road there does not plainly run that way it is a warning and no more: shutting the wrong side would be worse than nothing.
 */
class Tfl(private val now: () -> Long = System::currentTimeMillis, private val get: () -> String = { String(Http.bytes(URL, 20_000), Charsets.UTF_8) }) {
    private var kept: List<OnlineIncident>? = null
    private var askedAt = 0L
    private var gotAt = 0L

    /** What is wrong in the box, null when it cannot be had. Asked for once in five minutes at most; news older than 20 minutes is dropped. */
    @Synchronized
    fun incidents(b: TrafficLayer.Box): List<OnlineIncident>? {
        if (b.north < SOUTH || b.south > NORTH || b.east < WEST || b.west > EAST) return emptyList()
        val t = now()
        if (askedAt == 0L || t - askedAt > ASK_MS || t < askedAt) {
            askedAt = t
            runCatching { read(get(), t) }.onSuccess { kept = it; gotAt = t }
        }
        if (t - gotAt > OLD_MS) kept = null
        return kept?.filter { i -> i.points.toList().chunked(2).any { it[0] in b.south..b.north && it[1] in b.west..b.east } }
    }

    companion object {
        const val URL = "https://api.tfl.gov.uk/Road/all/Disruption"
        private const val ASK_MS = 5 * 60_000L
        private const val OLD_MS = 20 * 60_000L
        // Greater London and a little more.
        private const val SOUTH = 51.25; private const val NORTH = 51.72; private const val WEST = -0.55; private const val EAST = 0.36

        /** TfL's list as ours, only what is going on at [nowMs]. Throws when it is no such list. */
        fun read(json: String, nowMs: Long): List<OnlineIncident> {
            val a = JSONArray(json)
            return (0 until a.length()).flatMap { k -> runCatching { one(a.getJSONObject(k), nowMs) }.getOrDefault(emptyList()) }
        }

        private fun one(o: JSONObject, nowMs: Long): List<OnlineIncident> {
            if (!o.optString("status").startsWith("Active")) return emptyList()
            fun time(name: String) = o.optString(name).takeIf { it.isNotBlank() && it != "null" }?.let { Instant.parse(it).toEpochMilli() }
            if ((time("startDateTime") ?: 0L) > nowMs || (time("endDateTime") ?: Long.MAX_VALUE) < nowMs) return emptyList()
            val out = ArrayList<OnlineIncident>()
            val streets = o.optJSONArray("streets") ?: JSONArray()
            for (i in 0 until streets.length()) {
                val s = streets.getJSONObject(i)
                if (s.optString("closure") != "Closed") continue
                val said = s.optString("directions").lowercase()
                val both = said.startsWith("both") || said.startsWith("all")
                val way = COMPASS.entries.firstOrNull { said.startsWith(it.key) }?.value
                val parts = s.optJSONArray("segments") ?: continue
                for (j in 0 until parts.length()) {
                    val line = line(parts.getJSONObject(j).optString("lineString"))
                    if (line.size < 4) continue
                    val back = DoubleArray(line.size) { line[line.size - 2 - it / 2 * 2 + it % 2] }
                    // How far the line, as drawn, is from the way that is shut: near 0 it is that way, near 180 it is the other.
                    val turn = if (way == null) 90.0 else {
                        val n = line.size
                        val along = Math.toDegrees(Math.atan2((line[n - 1] - line[1]) * Math.cos(Math.toRadians(line[0])), line[n - 2] - line[0]))
                        Math.abs(Math.IEEEremainder(along - way, 360.0))
                    }
                    if (both || turn <= SURE_DEG) out += OnlineIncident(line, CLOSED, 0.0)
                    if (both || turn >= 180 - SURE_DEG) out += OnlineIncident(back, CLOSED, 0.0)
                    if (!both && turn > SURE_DEG && turn < 180 - SURE_DEG) for (x in listOf(line, back)) out += OnlineIncident(x, LANE_CLOSED, 0.0)
                }
            }
            if (out.isNotEmpty()) return out
            // A place only. Roadworks go on for months and are no news; a crash is.
            val serious = o.optString("severity") in setOf("Serious", "Severe")
            val category = o.optString("category") + " " + o.optString("subCategory")
            val what = when {
                "ollision" in category || "ccident" in category -> CRASH
                "reakdown" in category || "roken" in category -> BROKEN_DOWN
                "lood" in category -> FLOOD
                serious && "ncident" in category -> DANGER
                else -> return emptyList()
            }
            return place(o.optString("point")).takeIf { it.size == 2 }?.let { listOf(OnlineIncident(it, what, 0.0)) }.orEmpty()
        }

        /** "[[lon,lat],[lon,lat]]" as lat, lon, ... */
        private fun line(s: String): DoubleArray = runCatching {
            val a = JSONArray(s)
            DoubleArray(a.length() * 2) { a.getJSONArray(it / 2).getDouble(1 - it % 2) }
        }.getOrDefault(DoubleArray(0))

        private fun place(s: String): DoubleArray = runCatching { JSONArray(s).let { doubleArrayOf(it.getDouble(1), it.getDouble(0)) } }.getOrDefault(DoubleArray(0))

        /** Things known only as a place get the bit of [route] beside them, if there is one within 20 m; the others are left as they are. */
        fun onRoute(list: List<OnlineIncident>, route: DoubleArray): List<OnlineIncident> = list.mapNotNull { i ->
            if (i.points.size != 2) return@mapNotNull i
            var best = 20.0
            var at = -1
            for (k in 0 until route.size / 2 - 1) {
                // Straight pieces of a route are short near junctions and long between them: try along each.
                val d = Engine.distanceM(route[2 * k], route[2 * k + 1], route[2 * k + 2], route[2 * k + 3])
                val n = maxOf(1, (d / 10).toInt())
                if (Engine.distanceM(route[2 * k], route[2 * k + 1], i.points[0], i.points[1]) > d + best) continue
                for (j in 0..n) {
                    val f = j.toDouble() / n
                    val m = Engine.distanceM(route[2 * k] + (route[2 * k + 2] - route[2 * k]) * f, route[2 * k + 1] + (route[2 * k + 3] - route[2 * k + 1]) * f, i.points[0], i.points[1])
                    if (m < best) { best = m; at = k }
                }
            }
            if (at < 0) null else OnlineIncident(route.copyOfRange(2 * at, 2 * at + 4), i.category, i.delayS)
        }

        private val COMPASS = mapOf("northbound" to 0.0, "eastbound" to 90.0, "southbound" to 180.0, "westbound" to 270.0,
            "north east" to 45.0, "south east" to 135.0, "south west" to 225.0, "north west" to 315.0)
        private const val SURE_DEG = 60.0

        // The live traffic's numbers, as TomTom gives them.
        private const val CRASH = 1
        private const val DANGER = 3
        private const val LANE_CLOSED = 7
        private const val CLOSED = 8
        private const val FLOOD = 11
        private const val BROKEN_DOWN = 14
    }
}
