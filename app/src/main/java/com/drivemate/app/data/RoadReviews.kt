package com.drivemate.app.data

import android.content.Context
import com.drivemate.app.engine.Navigation
import java.io.File
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject

/**
 * Places from past drives where our map and the online service disagree, and what the driver says they saw there.
 * Kept on this phone. What the online service says is kept only until the question is answered: the driver's own answer is what stays.
 */
class RoadReviews(context: Context) {
    enum class State { Waiting, Answered, NotSure }

    data class Item(
        val place: Navigation.Difference, val timeMs: Long, val mapDate: String,
        val state: State = State.Waiting, val mph: Int = 0, val lanes: String = "", /** Of a toll, an unpaved road or a number: which words were right. */ val said: String = "",
    ) {
        /** Our map was right: nothing to correct, and it is not asked again. */
        val mapWasRight: Boolean get() = state == State.Answered && (if (place.what.isNotEmpty()) said == place.mapSays else if (place.lanes) lanes == place.mapLanes else mph == place.mapMph)
    }

    private val file = File(context.filesDir, "road-reviews.json")
    private val _all = MutableStateFlow(load())
    val all: StateFlow<List<Item>> = _all.asStateFlow()

    val waiting: List<Item> get() = _all.value.filter { it.state == State.Waiting }

    /** The differences of the drive that began at [startMs], so far: the ones that matter most, and none asked before. */
    @Synchronized
    fun driven(startMs: Long, found: List<Navigation.Difference>, mapDate: String) {
        val before = _all.value.filter { it.timeMs != startMs }
        // A place nobody answered about before is asked about again, now that it was driven again.
        val others = before.filterNot { b -> b.state == State.Waiting && found.any { same(it, b.place) } }
        val fresh = found.filter { d -> others.none { same(it.place, d) } }.sortedBy { it.rank }.take(A_DRIVE)
        // Old questions nobody answered make way; answers stay.
        val keep = others.filter { it.state != State.Waiting } + others.filter { it.state == State.Waiting }.takeLast(WAITING - fresh.size)
        save(keep + fresh.map { Item(it, startMs, mapDate) })
    }

    @Synchronized
    fun answer(item: Item, mph: Int = 0, lanes: String = "", said: String = "") = replace(item, item.copy(place = item.place.copy(theirMph = 0, theirLanes = "", theirSays = ""), state = State.Answered, mph = mph, lanes = lanes, said = said))

    /** The driver put it right on the spot: an answer at once, in place of any other for the same road. */
    @Synchronized
    fun corrected(place: Navigation.Difference, mph: Int, nowMs: Long, mapDate: String) =
        save(_all.value.filterNot { same(it.place, place) } + Item(place, nowMs, mapDate, State.Answered, mph))

    /** Takes [place]'s answer back. */
    @Synchronized
    fun takeBack(place: Navigation.Difference) = save(_all.value.filterNot { it.place == place })

    @Synchronized
    fun notSure(item: Item) = replace(item, item.copy(place = item.place.copy(theirMph = 0, theirLanes = "", theirSays = ""), state = State.NotSure))

    @Synchronized
    fun forget() = save(emptyList())

    private fun replace(old: Item, new: Item) = save(_all.value.map { if (it == old) new else it })

    /** The answers as the engine reads them. */
    fun answers(): List<String> = _all.value.filter { it.state == State.Answered && it.place.what.isEmpty() }.map { i ->
        val p = i.place
        listOf(if (p.lanes) "1" else "0", if (p.oneWay || p.lanes) "0" else "1", "${i.mph}", i.lanes, p.points).joinToString("\t")
    }

    private fun same(a: Navigation.Difference, b: Navigation.Difference): Boolean {
        if (a.lanes != b.lanes || a.what != b.what || a.way != b.way) return false
        // A limit is asked once for a road, whichever way it was driven; lanes once for each way up to a junction.
        return !a.lanes || Math.abs((a.headingDeg - b.headingDeg + 540) % 360 - 180) < 60
    }

    private fun load(): List<Item> = runCatching {
        val a = JSONArray(file.readText())
        (0 until a.length()).map { a.getJSONObject(it) }.map { o ->
            Item(
                Navigation.Difference(o.getBoolean("lanes"), o.getInt("rank"), o.getString("road"), o.getLong("way"), o.getBoolean("oneWay"),
                    o.getDouble("heading"), o.getInt("mapMph"), o.getString("mapLanes"), o.getString("points"), o.optInt("theirMph"), o.optString("theirLanes"),
                    o.optString("what"), o.optString("mapSays"), o.optString("theirSays")),
                o.getLong("time"), o.getString("map"), State.valueOf(o.getString("state")), o.getInt("mph"), o.getString("saidLanes"), o.optString("said"),
            )
        }
    }.getOrDefault(emptyList())

    private fun save(list: List<Item>) {
        val a = JSONArray()
        for (i in list) a.put(JSONObject().put("lanes", i.place.lanes).put("rank", i.place.rank).put("road", i.place.road).put("way", i.place.way)
            .put("oneWay", i.place.oneWay).put("heading", i.place.headingDeg).put("mapMph", i.place.mapMph).put("mapLanes", i.place.mapLanes)
            .put("points", i.place.points).put("time", i.timeMs).put("map", i.mapDate).put("state", i.state.name).put("mph", i.mph).put("saidLanes", i.lanes)
            .put("theirMph", i.place.theirMph).put("theirLanes", i.place.theirLanes)
            .put("what", i.place.what).put("mapSays", i.place.mapSays).put("theirSays", i.place.theirSays).put("said", i.said))
        file.writeText(a.toString())
        _all.value = list
    }

    companion object {
        /** Questions from one drive at most, those that matter most. */
        const val A_DRIVE = 30
        const val WAITING = 60
    }
}
