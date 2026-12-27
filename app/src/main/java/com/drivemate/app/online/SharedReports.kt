package com.drivemate.app.online

import com.drivemate.app.routing.SharedHazards
import com.drivemate.app.routing.SharedHazards.Hazard
import com.drivemate.app.routing.SharedHazards.Kind
import java.io.IOException
import java.util.Locale
import kotlin.math.floor
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONObject

/**
 * Reports shared with every driver who uses the same server (server/reports in this repository). There is no server unless the driver has put
 * its address in Settings, and nothing is sent or asked before that. No name, account or phone number goes with a report: what, where, which
 * way and when. To ask for reports the phone says only which squares of about ten miles it wants.
 */
class SharedReports(private val server: () -> String) {
    private val _near = MutableStateFlow<List<Hazard>>(emptyList())
    /** Round about, as of the last answer. */
    val near: StateFlow<List<Hazard>> = _near.asStateFlow()

    val on: Boolean get() = address(server()) != null

    fun clear() { _near.value = emptyList() }

    /** Call off the main thread. Throws when it did not arrive. */
    fun send(h: Hazard) {
        val to = address(server()) ?: throw IOException("No server")
        Http.post("$to/v1/reports", JSONObject().put("kind", h.kind.name).put("road", h.road.take(40)).put("lat", round(h.lat)).put("lon", round(h.lon)).apply { h.headingDeg?.let { put("heading", Math.round(it).toInt() % 360) } })
    }

    /** What is reported round about, for the next minutes. With no answer the last one is kept until each report is over. Call off the main thread. */
    fun refresh(lat: Double, lon: Double, nowMs: Long) {
        val to = address(server()) ?: return clear()
        val y = floor(lat / CELL).toInt()
        val x = floor(lon / CELL).toInt()
        val cells = (-1..1).flatMap { j -> (-1..1).map { i -> "${y + j}_${x + i}" } }.joinToString(",")
        val got = runCatching { Http.get("$to/v1/reports?cells=$cells").getJSONArray("reports") }.getOrNull()
        _near.value = (if (got == null) _near.value else (0 until minOf(got.length(), MOST)).mapNotNull { read(got.getJSONObject(it)) }).filter { it.untilMs > nowMs }
    }

    companion object {
        /** Squares of a fifth of a degree: about fourteen miles by eight. The server has the same. */
        const val CELL = 0.2
        private const val MOST = 500

        /** The address as it is used, or null when it is none: only a plain https one. */
        fun address(text: String): String? = text.trim().trimEnd('/').takeIf { Regex("https://[A-Za-z0-9.-]+(:\\d{1,5})?(/[A-Za-z0-9._~/-]*)?").matches(it) }

        private fun round(v: Double) = "%.5f".format(Locale.ROOT, v).toDouble()

        /** Whatever does not fit is left out: it comes from anybody. */
        internal fun read(o: JSONObject): Hazard? = runCatching {
            val lat = o.getDouble("lat")
            val lon = o.getDouble("lon")
            if (lat !in 49.0..61.5 || lon !in -9.0..2.5) return null
            Hazard(Kind.valueOf(o.getString("kind")), o.optString("road").filter { it.isLetterOrDigit() || it in " '()-/" }.take(40), lat, lon,
                if (o.isNull("heading")) null else o.getDouble("heading").takeIf { it in 0.0..360.0 }, o.getLong("seen"), o.optInt("drivers", 1).coerceIn(1, 999))
        }.getOrNull()
    }
}
