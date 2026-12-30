package com.drivemate.app.data

import android.content.Context
import android.util.AtomicFile
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Locale

/** A way the driver keeps: its places, not its roads, so that it is planned afresh each time. [from] null: from wherever the car is. */
data class SavedRoute(val name: String, val from: SavedPlace?, val stops: List<SavedPlace>, val to: SavedPlace) {
    fun toJson(): JSONObject = JSONObject().put("name", name).put("stops", JSONArray(stops.map { it.toJson() })).put("to", to.toJson()).apply { from?.let { put("from", it.toJson()) } }

    /** As a message: words for a person, and all that another DriveMate needs to read it back. */
    fun text(): String = buildString {
        append(HEAD).append(' ').append(oneLine(name)).append('\n')
        from?.let { append(line("From", it)) }
        for (s in stops) append(line("Stop", s))
        append(line("To", to))
        append("Has the other one DriveMate too? Share this message to it.")
    }

    companion object {
        private const val HEAD = "DriveMate route:"
        const val MOST_STOPS = 20
        private val PLACE = Regex("^(From|Stop|To): (.*) \\((-?\\d{1,3}\\.\\d+), (-?\\d{1,3}\\.\\d+)\\)$")

        private fun oneLine(s: String) = s.replace(Regex("\\s+"), " ").trim()
        private fun line(what: String, p: SavedPlace) = "%s: %s (%.5f, %.5f)\n".format(Locale.UK, what, oneLine(p.name + if (p.area.isBlank()) "" else ", ${p.area}"), p.lat, p.lon)

        fun fromJson(o: JSONObject): SavedRoute {
            val stops = o.getJSONArray("stops")
            return SavedRoute(o.getString("name"), o.optJSONObject("from")?.let(SavedPlace::fromJson), (0 until stops.length()).map { SavedPlace.fromJson(stops.getJSONObject(it)) }, SavedPlace.fromJson(o.getJSONObject("to")))
        }

        /** Null: the message is no route, or not a whole one. */
        fun read(text: String): SavedRoute? {
            val lines = text.lines().map { it.trim() }
            val head = lines.firstOrNull { it.startsWith(HEAD) } ?: return null
            val places = lines.mapNotNull { l ->
                PLACE.matchEntire(l)?.groupValues?.let { g ->
                    val lat = g[3].toDoubleOrNull()
                    val lon = g[4].toDoubleOrNull()
                    if (lat == null || lon == null || lat !in -90.0..90.0 || lon !in -180.0..180.0) null else g[1] to SavedPlace(g[2].take(120).ifBlank { "A place" }, "", lat, lon)
                }
            }
            val to = places.lastOrNull { it.first == "To" }?.second ?: return null
            return SavedRoute(head.removePrefix(HEAD).trim().take(80).ifBlank { to.name }, places.firstOrNull { it.first == "From" }?.second, places.filter { it.first == "Stop" }.map { it.second }.take(MOST_STOPS), to)
        }
    }
}

/** A drive for later. [leaveMs]: when to set off; [arriveMs]: when to be there, if that was what was asked. [said]: the driver has been reminded. */
data class PlannedDrive(val id: String, val route: SavedRoute, val leaveMs: Long, val arriveMs: Long?, val said: Boolean = false) {
    /** Some time before setting off: Android may bring it a few minutes late. */
    val remindMs: Long get() = leaveMs - 15 * 60_000L

    fun toJson(): JSONObject = JSONObject().put("id", id).put("route", route.toJson()).put("leave", leaveMs).put("said", said).apply { arriveMs?.let { put("arrive", it) } }

    companion object {
        fun fromJson(o: JSONObject) = PlannedDrive(o.getString("id"), SavedRoute.fromJson(o.getJSONObject("route")), o.getLong("leave"), if (o.has("arrive")) o.getLong("arrive") else null, o.optBoolean("said"))
    }
}

/** A drive that is over. Kept only when the driver wants that. */
data class PastTrip(val to: SavedPlace, val atMs: Long, val minutes: Int, val arrived: Boolean) {
    fun toJson(): JSONObject = JSONObject().put("to", to.toJson()).put("at", atMs).put("min", minutes).put("there", arrived)

    companion object { fun fromJson(o: JSONObject) = PastTrip(SavedPlace.fromJson(o.getJSONObject("to")), o.getLong("at"), o.getInt("min"), o.optBoolean("there")) }
}

/** Saved routes, planned drives and past trips, on this phone only. */
class TripBook(context: Context) {
    data class All(val routes: List<SavedRoute> = emptyList(), val planned: List<PlannedDrive> = emptyList(), val past: List<PastTrip> = emptyList())

    private val file = AtomicFile(File(context.filesDir, "trip-book.json"))
    private val _all = MutableStateFlow(load())
    val all: StateFlow<All> = _all.asStateFlow()

    private fun <T> list(o: JSONObject, key: String, read: (JSONObject) -> T): List<T> {
        val a = o.optJSONArray(key) ?: return emptyList()
        return (0 until a.length()).mapNotNull { i -> runCatching { read(a.getJSONObject(i)) }.getOrNull() }
    }

    private fun load(): All = runCatching {
        val o = JSONObject(String(file.readFully()))
        All(list(o, "routes") { SavedRoute.fromJson(it) }, list(o, "planned") { PlannedDrive.fromJson(it) }, list(o, "past") { PastTrip.fromJson(it) })
    }.getOrDefault(All())

    @Synchronized
    private fun set(a: All) {
        _all.value = a
        val o = JSONObject().put("routes", JSONArray(a.routes.map { it.toJson() })).put("planned", JSONArray(a.planned.map { it.toJson() })).put("past", JSONArray(a.past.map { it.toJson() }))
        runCatching {
            val out = file.startWrite()
            runCatching { out.write(o.toString().toByteArray()) }.onSuccess { file.finishWrite(out) }.onFailure { file.failWrite(out) }
        }
    }

    /** All but the past drives, which stay on the phone they were driven with. */
    fun backup(): JSONObject = _all.value.let { a -> JSONObject().put("routes", JSONArray(a.routes.map { it.toJson() })).put("planned", JSONArray(a.planned.map { it.toJson() })) }

    /** Added to what there is; one of the same name is replaced. */
    fun restore(o: JSONObject) {
        val routes = list(o, "routes") { SavedRoute.fromJson(it) }
        val planned = list(o, "planned") { PlannedDrive.fromJson(it) }
        _all.value.let { a ->
            set(a.copy(routes = (routes + a.routes.filterNot { k -> routes.any { it.name.equals(k.name, ignoreCase = true) } }).take(MOST),
                planned = (planned + a.planned.filterNot { k -> planned.any { it.id == k.id } }).sortedBy { it.leaveMs }.takeLast(MOST)))
        }
    }

    /** One of the same name is replaced. */
    fun save(r: SavedRoute) = _all.value.let { a -> set(a.copy(routes = (listOf(r) + a.routes.filterNot { it.name.equals(r.name, ignoreCase = true) }).take(MOST))) }
    fun drop(r: SavedRoute) = _all.value.let { a -> set(a.copy(routes = a.routes - r)) }

    /** Those long over go. */
    fun plan(p: PlannedDrive) = _all.value.let { a -> set(a.copy(planned = (a.planned.filter { it.leaveMs > System.currentTimeMillis() - 12 * 3_600_000L } + p).sortedBy { it.leaveMs }.takeLast(MOST))) }
    fun drop(p: PlannedDrive) = _all.value.let { a -> set(a.copy(planned = a.planned.filterNot { it.id == p.id })) }
    fun said(p: PlannedDrive) = _all.value.let { a -> set(a.copy(planned = a.planned.map { if (it.id == p.id) it.copy(said = true) else it })) }

    fun add(t: PastTrip) = _all.value.let { a -> set(a.copy(past = (listOf(t) + a.past).take(MOST_PAST))) }
    fun forgetPast() = _all.value.let { a -> set(a.copy(past = emptyList())) }
    fun forgetRoutes() = _all.value.let { a -> set(a.copy(routes = emptyList(), planned = emptyList())) }

    private companion object {
        const val MOST = 100
        const val MOST_PAST = 200
    }
}
