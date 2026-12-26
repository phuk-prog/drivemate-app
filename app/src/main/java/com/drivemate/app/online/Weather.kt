package com.drivemate.app.online

import com.drivemate.app.data.VehicleKind
import com.drivemate.app.engine.Engine
import org.json.JSONArray
import org.json.JSONObject
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/**
 * The weather the driver will meet: the forecast for each stretch of the route at the hour the car gets there. Weather data by
 * Open-Meteo.com (CC BY 4.0), without a key. Off until the driver turns it on, because places along the route are sent, rounded to
 * about two miles, and nothing else. A forecast is not the state of the road, so it warns and never changes the way.
 */
object Weather {
    /** A place on the route, and when the car gets there. */
    data class Stop(val lat: Double, val lon: Double, val alongM: Double, val atS: Long, val headingDeg: Double)

    enum class Kind(val words: String) { Snow("Snow"), Ice("Ice possible"), Wind("Strong wind"), Rain("Heavy rain"), Fog("Thick fog") }

    /** [worst]: gusts in mph for wind, else 0. */
    data class Warning(val kind: Kind, val alongM: Double, val lat: Double, val lon: Double, val atS: Long, val worst: Int = 0, val near: String = "") {
        val text: String get() {
            val time = DateTimeFormatter.ofPattern("HH:mm").format(Instant.ofEpochSecond(atS).atZone(ZoneId.systemDefault()))
            return kind.words + (if (kind == Kind.Wind) ", gusts of $worst mph" else "") + (if (near.isNotBlank()) " near $near" else "") + " about $time"
        }
    }

    /** One every 25 km or so, no more than twelve: what the forecast's own grid can tell apart. */
    fun stops(route: DoubleArray, fromM: Double, seconds: Double, nowS: Long): List<Stop> {
        val n = route.size / 2
        if (n < 2) return emptyList()
        val at = DoubleArray(n)
        for (i in 1 until n) at[i] = at[i - 1] + Engine.distanceM(route[2 * i - 2], route[2 * i - 1], route[2 * i], route[2 * i + 1])
        val left = at[n - 1] - fromM
        if (left < 500) return emptyList()
        val count = Math.ceil(left / 25_000.0).toInt().coerceIn(1, 11)
        val out = ArrayList<Stop>()
        var i = 1
        for (k in 0..count) {
            val m = fromM + left * k / count
            while (i < n - 1 && at[i] < m) i++
            val d = at[i] - at[i - 1]
            val f = if (d > 0) ((m - at[i - 1]) / d).coerceIn(0.0, 1.0) else 0.0
            val aLat = route[2 * i - 2]; val aLon = route[2 * i - 1]; val bLat = route[2 * i]; val bLon = route[2 * i + 1]
            val heading = Math.toDegrees(Math.atan2((bLon - aLon) * Math.cos(Math.toRadians(aLat)), bLat - aLat))
            out += Stop(aLat + (bLat - aLat) * f, aLon + (bLon - aLon) * f, m, nowS + (seconds * k / count).toLong(), heading)
        }
        return out
    }

    /** The address to ask. Places are rounded: the forecast is no finer, and nobody needs to know the street. */
    fun address(stops: List<Stop>): String {
        fun list(v: (Stop) -> Double) = stops.joinToString(",") { "%.2f".format(java.util.Locale.ROOT, Math.round(v(it) * 40) / 40.0) }
        return "https://api.open-meteo.com/v1/forecast?latitude=${list { it.lat }}&longitude=${list { it.lon }}" +
            "&hourly=temperature_2m,precipitation,snowfall,visibility,wind_gusts_10m,wind_direction_10m&wind_speed_unit=mph&timeformat=unixtime&timezone=GMT&forecast_days=2&past_hours=3"
    }

    /** What the answer means for [kind] of vehicle; the worst of each kind only, in driving order. Throws when it is no such answer. */
    fun read(answer: String, stops: List<Stop>, kind: VehicleKind): List<Warning> {
        val all = if (answer.trimStart().startsWith("[")) JSONArray(answer) else JSONArray().put(JSONObject(answer))
        val found = ArrayList<Pair<Warning, Double>>()
        for (k in 0 until minOf(all.length(), stops.size)) {
            val s = stops[k]
            val h = all.getJSONObject(k).getJSONObject("hourly")
            val times = h.getJSONArray("time")
            // The hour that has the time in it; past the end of the forecast nothing is known.
            val i = (0 until times.length()).lastOrNull { times.getLong(it) <= s.atS } ?: continue
            if (s.atS - times.getLong(i) > 3600) continue
            fun v(name: String, j: Int = i) = h.optJSONArray(name)?.optDouble(j, Double.NaN) ?: Double.NaN
            fun add(what: Kind, how: Double, mph: Int = 0) { found += Warning(what, s.alongM, s.lat, s.lon, s.atS, mph) to how }
            val temp = v("temperature_2m")
            val wet = (maxOf(0, i - 3)..i).sumOf { v("precipitation", it).let { x -> if (x.isNaN()) 0.0 else x } }
            val snow = v("snowfall")
            if (snow >= 0.2) add(Kind.Snow, snow)
            else if ((temp <= 1.0 && wet >= 0.1) || temp <= -2.0) add(Kind.Ice, -temp)
            if (v("precipitation") >= 5.0 && !(snow >= 0.2)) add(Kind.Rain, v("precipitation"))
            if (v("visibility") < 200.0) add(Kind.Fog, -v("visibility"))
            val gust = v("wind_gusts_10m")
            // A caravan or a high side is caught from the side: then less will do.
            val side = Math.abs(Math.sin(Math.toRadians(v("wind_direction_10m") - s.headingDeg)))
            val limit = when (kind) {
                VehicleKind.Caravan -> if (side > 0.5) 35.0 else 45.0
                VehicleKind.Van, VehicleKind.Lorry -> if (side > 0.5) 45.0 else 55.0
                VehicleKind.Motorbike -> 40.0
                else -> 55.0
            }
            if (gust >= limit) add(Kind.Wind, gust, gust.toInt())
        }
        return found.groupBy { it.first.kind }.values.map { l -> l.maxBy { it.second }.first }.sortedBy { it.alongM }
    }

    /** Off the main thread. Null when it cannot be had: that is not the same as good weather. */
    fun ask(stops: List<Stop>, kind: VehicleKind, get: (String) -> String = { String(Http.bytes(it), Charsets.UTF_8) }): List<Warning>? =
        if (stops.isEmpty()) emptyList() else runCatching { read(get(address(stops)), stops, kind) }.getOrNull()
}
