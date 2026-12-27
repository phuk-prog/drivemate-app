package com.drivemate.app.routing

import android.content.Context
import android.util.AtomicFile
import com.drivemate.app.engine.Engine
import com.drivemate.app.ui.near
import java.io.File
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale
import kotlin.math.abs
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject

/**
 * Something wrong on a road, passed from one driver to another as an ordinary message: no server, and nobody else sees it. The words can be
 * read by anybody; DriveMate reads them back when they are shared to it. It is one person's word, so it only ever warns: routes are not
 * changed by it. Kept on this phone until it is likely to be over.
 */
class SharedHazards(context: Context, private val now: () -> Long = System::currentTimeMillis) {
    /** [headingDeg]: the way the car went that saw it; null: not known, and then it is for both ways. */
    data class Hazard(val kind: Kind, val road: String, val lat: Double, val lon: Double, val headingDeg: Double?, val seenMs: Long,
        /** From the server for shared reports: how many drivers have said so. 0: a message that somebody sent. */ val drivers: Int = 0) {
        val untilMs: Long get() = seenMs + kind.hours * 3_600_000L
    }

    enum class Kind(val words: String, val hours: Int) {
        Flood("Flood", 24), Object("Something on the road", 3), Crash("Crash", 3), Closed("Road closed", 24), Ice("Ice", 8), Pothole("Pothole", 30 * 24),
        Traffic("Traffic", 1), Police("Police", 1), Weather("Bad weather", 3), Lane("Blocked lane", 6), MobileCamera("Mobile speed camera", 2), Other("Hazard", 6);

        companion object { fun of(words: String): Kind = entries.firstOrNull { it.words.equals(words.trim(), ignoreCase = true) } ?: Other }
    }

    private val file = AtomicFile(File(context.filesDir, "friends-hazards.json"))
    private val _all = MutableStateFlow(load())
    val all: StateFlow<List<Hazard>> = _all.asStateFlow()

    private fun load(): List<Hazard> = runCatching {
        val a = JSONArray(String(file.readFully()))
        (0 until a.length()).map { a.getJSONObject(it) }.map { o ->
            Hazard(Kind.valueOf(o.getString("kind")), o.getString("road"), o.getDouble("lat"), o.getDouble("lon"), if (o.has("heading")) o.getDouble("heading") else null, o.getLong("seen"))
        }.filter { it.untilMs > now() }
    }.getOrDefault(emptyList())

    private fun set(l: List<Hazard>) {
        _all.value = l
        val a = JSONArray(l.map { h -> JSONObject().put("kind", h.kind.name).put("road", h.road).put("lat", h.lat).put("lon", h.lon).put("seen", h.seenMs).apply { h.headingDeg?.let { put("heading", it) } } })
        runCatching {
            val out = file.startWrite()
            runCatching { out.write(a.toString().toByteArray()) }.onSuccess { file.finishWrite(out) }.onFailure { file.failWrite(out) }
        }
    }

    fun add(h: Hazard) = set((_all.value.filter { it.untilMs > now() && !(it.kind == h.kind && near(it.lat, it.lon, h.lat, h.lon) < 50) } + h).takeLast(MOST))
    fun clear() = set(emptyList())

    /** The ones that count now. */
    fun current(): List<Hazard> = _all.value.filter { it.untilMs > now() }

    companion object {
        private const val MOST = 100
        private const val HEAD = "DriveMate hazard:"
        private val TIME = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm", Locale.UK)
        private val UK: ZoneId = ZoneId.of("Europe/London")

        /** The message: words for a person, and all that DriveMate needs to read it back. */
        fun text(h: Hazard): String {
            val place = "%.5f, %.5f".format(Locale.UK, h.lat, h.lon)
            return "$HEAD ${h.kind.words}\nRoad: ${h.road.ifBlank { "no name" }}\nPlace: $place" + (h.headingDeg?.let { "\nDriving towards: ${Math.round(it) % 360}°" } ?: "") +
                "\nSeen: ${TIME.format(java.time.Instant.ofEpochMilli(h.seenMs).atZone(UK))}\nhttps://www.openstreetmap.org/?mlat=%.5f&mlon=%.5f#map=17/%.5f/%.5f".format(Locale.UK, h.lat, h.lon, h.lat, h.lon) +
                "\nHas the other one DriveMate too? Share this message to it."
        }

        /** Null: this is no hazard message, it is not in the UK, or it is over. Whatever else is in it is not looked at: it can come from anybody. */
        fun read(message: String, nowMs: Long): Hazard? {
            val m = message.take(2000)
            val at = m.indexOf(HEAD)
            if (at < 0) return null
            fun line(name: String) = Regex("$name([^\\n]{1,80})").find(m, at)?.groupValues?.get(1)?.trim()
            val (lat, lon) = line("Place:")?.split(',')?.mapNotNull { it.trim().toDoubleOrNull() }?.takeIf { it.size == 2 } ?: return null
            if (lat !in 49.0..61.5 || lon !in -9.0..2.5) return null
            val seen = runCatching { LocalDateTime.parse(line("Seen:").orEmpty(), TIME).atZone(UK).toInstant().toEpochMilli() }.getOrNull() ?: return null
            if (seen > nowMs + 10 * 60_000) return null
            val road = line("Road:").orEmpty().filter { it.isLetterOrDigit() || it in " '()-/" }.take(40).takeIf { it != "no name" }.orEmpty()
            val heading = line("Driving towards:")?.trimEnd('°')?.toDoubleOrNull()?.takeIf { it in 0.0..360.0 }
            return Hazard(Kind.of(line(HEAD).orEmpty()), road, lat, lon, heading, seen).takeIf { it.untilMs > nowMs }
        }

        /** How far along [route] (lat, lon, ...) each one is met, going its way; those that are not on it are left out. */
        fun along(route: DoubleArray, list: List<Hazard>): List<Pair<Double, Hazard>> {
            if (list.isEmpty() || route.size < 4) return emptyList()
            val best = DoubleArray(list.size) { ON_ROAD_M }
            val at = DoubleArray(list.size) { -1.0 }
            var done = 0.0
            for (i in 1 until route.size / 2) {
                val aLat = route[2 * i - 2]; val aLon = route[2 * i - 1]; val bLat = route[2 * i]; val bLon = route[2 * i + 1]
                val east = Math.cos(Math.toRadians(aLat)) * 111_320.0
                val dx = (bLon - aLon) * east; val dy = (bLat - aLat) * 111_320.0
                val length = Math.hypot(dx, dy)
                for ((k, h) in list.withIndex()) {
                    if (abs(h.lat - aLat) * 111_320.0 > length + ON_ROAD_M) continue
                    val px = (h.lon - aLon) * east; val py = (h.lat - aLat) * 111_320.0
                    val t = if (length > 0) ((px * dx + py * dy) / (length * length)).coerceIn(0.0, 1.0) else 0.0
                    val off = Math.hypot(px - t * dx, py - t * dy)
                    if (off < best[k] && sameWay(h, Math.toDegrees(Math.atan2(dx, dy)))) { best[k] = off; at[k] = done + t * length }
                }
                done += length
            }
            return list.indices.filter { at[it] >= 0 }.map { at[it] to list[it] }.sortedBy { it.first }
        }

        /** With no route: ahead of the car, near, and for its direction. */
        fun ahead(lat: Double, lon: Double, headingDeg: Double, withinM: Double, list: List<Hazard>): Hazard? = list.filter { h ->
            val m = Engine.distanceM(lat, lon, h.lat, h.lon)
            val to = Math.toDegrees(Math.atan2((h.lon - lon) * Math.cos(Math.toRadians(lat)), h.lat - lat))
            m in 50.0..withinM && turn(to, headingDeg) < 25 && sameWay(h, headingDeg)
        }.minByOrNull { Engine.distanceM(lat, lon, it.lat, it.lon) }

        /** A flood or a closed road is there for both directions. */
        private fun sameWay(h: Hazard, headingDeg: Double) = h.headingDeg == null || h.kind == Kind.Flood || h.kind == Kind.Closed || h.kind == Kind.Ice || turn(h.headingDeg, headingDeg) < 60
        private fun turn(a: Double, b: Double) = abs(((a - b) % 360 + 540) % 360 - 180)

        private const val ON_ROAD_M = 25.0

        /** "Flood on the A361, seen 2 h ago by somebody you know". */
        fun words(h: Hazard, nowMs: Long): String {
            val min = ((nowMs - h.seenMs) / 60_000).coerceAtLeast(0)
            val ago = if (min < 2) "just now" else if (min < 90) "$min min ago" else if (min < 36 * 60) "${(min + 30) / 60} hours ago" else "${(min + 720) / 1440} days ago"
            return h.kind.words + (if (h.road.isBlank()) "" else " on ${h.road}") + (if (h.drivers == 0) ", sent to you" else if (h.drivers == 1) ", reported by one driver" else ", reported by ${h.drivers} drivers") + ", seen $ago"
        }
    }
}
