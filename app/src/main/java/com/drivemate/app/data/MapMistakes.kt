package com.drivemate.app.data

import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/** Places where the driver says the map is wrong. Kept on this phone until the driver sends or clears them. */
class MapMistakes(context: Context) {
    data class Mistake(val kind: String, val road: String, val lat: Double, val lon: Double, val headingDeg: Double?, val timeMs: Long, val mapDate: String)

    companion object {
        val KINDS = listOf("Speed limit", "Lanes", "Turn not allowed", "Road closed or missing", "Camera", "Speed bump", "Name", "Pothole", "Something else")
        private const val MOST = 100
    }

    private val file = File(context.filesDir, "map-mistakes.json")
    private val _all = MutableStateFlow(load())
    val all: StateFlow<List<Mistake>> = _all.asStateFlow()

    private fun load(): List<Mistake> = runCatching {
        val a = JSONArray(file.readText())
        (0 until a.length()).map { a.getJSONObject(it) }.map { o ->
            Mistake(o.getString("kind"), o.getString("road"), o.getDouble("lat"), o.getDouble("lon"),
                if (o.has("heading")) o.getDouble("heading") else null, o.getLong("time"), o.getString("map"))
        }
    }.getOrDefault(emptyList())

    fun add(m: Mistake) = save((_all.value + m).takeLast(MOST))
    fun undo() = save(_all.value.dropLast(1))
    fun clear() = save(emptyList())

    private fun save(list: List<Mistake>) {
        val a = JSONArray()
        for (m in list) a.put(JSONObject().put("kind", m.kind).put("road", m.road).put("lat", m.lat).put("lon", m.lon)
            .put("time", m.timeMs).put("map", m.mapDate).apply { m.headingDeg?.let { put("heading", it) } })
        file.writeText(a.toString())
        _all.value = list
    }

    /** What is sent: one line a mistake, with a link to the place on OpenStreetMap. */
    fun text(): String = "DriveMate map mistakes\n" + _all.value.joinToString("\n") { m ->
        val day = DateTimeFormatter.ofPattern("d MMM yyyy HH:mm", Locale.UK).withZone(ZoneId.of("Europe/London")).format(Instant.ofEpochMilli(m.timeMs))
        val place = "%.5f, %.5f".format(Locale.UK, m.lat, m.lon)
        val going = m.headingDeg?.let { " heading %.0f°".format(Locale.UK, it) }.orEmpty()
        "- ${m.kind}: ${m.road.ifBlank { "unnamed road" }} at $place$going, $day, map ${m.mapDate.ifBlank { "as installed" }}. " +
            "https://www.openstreetmap.org/?mlat=%.5f&mlon=%.5f#map=19/%.5f/%.5f".format(Locale.UK, m.lat, m.lon, m.lat, m.lon)
    }
}
