package com.drivemate.app.data

import android.content.Context
import com.drivemate.app.ui.theme.ThemeChoice
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject

/** A place the driver can go to again: Home, Work, or a recent destination. */
data class SavedPlace(val name: String, val area: String, val lat: Double, val lon: Double) {
    fun toJson(): JSONObject = JSONObject().put("name", name).put("area", area).put("lat", lat).put("lon", lon)

    companion object {
        fun fromJson(o: JSONObject) = SavedPlace(o.getString("name"), o.optString("area"), o.getDouble("lat"), o.getDouble("lon"))
    }
}

/** The driver's settings and places, kept on the phone only. */
class Settings(context: Context) {
    data class Values(
        val theme: ThemeChoice = ThemeChoice.Auto,
        val voice: Boolean = true,
        /** Testing: keep a CSV of raw GPS fixes while the app runs (see TraceRecorder). Off by default. */
        val recordDrives: Boolean = false,
        val setupDone: Boolean = false,
        val addresses: List<SavedPlace> = emptyList(),
        val sectionFrom: SavedPlace? = null,
        val sectionTo: SavedPlace? = null,
        val avoidMotorways: Boolean = false,
        val avoidTolls: Boolean = false,
        val avoidFerries: Boolean = false,
        val home: SavedPlace? = null,
        val work: SavedPlace? = null,
        val recents: List<SavedPlace> = emptyList(),
        /** The last drives, each its real time over ours, for better arrival times. Nothing about where or when. */
        val driveRatios: List<Double> = emptyList(),
        /** Online extras: the driver's own keys, kept on this phone only. Empty: offline only. */
        val tomtomKey: String = "",
        val hereKey: String = "",
    ) {
        /** Avoid flags for the engine: 1 motorways, 2 tolls, 4 ferries. */
        val pace: Double get() = if (driveRatios.isEmpty()) 1.0 else com.drivemate.app.engine.Engine.learnedPace(driveRatios)
        val avoid: Int get() = (if (avoidMotorways) 1 else 0) or (if (avoidTolls) 2 else 0) or (if (avoidFerries) 4 else 0)
    }

    private val prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    private val _values = MutableStateFlow(load())
    val values: StateFlow<Values> = _values.asStateFlow()

    // Saves again on start, so keys stored before encryption were added get sealed too.
    init { update { it } }

    private fun load(): Values {
        fun place(key: String) = prefs.getString(key, null)?.let { runCatching { SavedPlace.fromJson(JSONObject(it)) }.getOrNull() }
        val recents = prefs.getString("recents", null)?.let { s ->
            runCatching { JSONArray(s).let { a -> (0 until a.length()).map { SavedPlace.fromJson(a.getJSONObject(it)) } } }.getOrNull()
        }.orEmpty()
        return Values(
            theme = runCatching { ThemeChoice.valueOf(prefs.getString("theme", "Auto")!!) }.getOrDefault(ThemeChoice.Auto),
            addresses = runCatching {
                val a = JSONArray(prefs.getString("addresses", "[]") ?: "[]")
                List(a.length()) { SavedPlace.fromJson(a.getJSONObject(it)) }
            }.getOrDefault(emptyList()),
            setupDone = prefs.getBoolean("setupDone", prefs.contains("voice")),
            voice = prefs.getBoolean("voice", true),
            recordDrives = prefs.getBoolean("recordDrives", false),
            avoidMotorways = prefs.getBoolean("avoidMotorways", false),
            avoidTolls = prefs.getBoolean("avoidTolls", false),
            avoidFerries = prefs.getBoolean("avoidFerries", false),
            sectionFrom = place("sectionFrom"), sectionTo = place("sectionTo"),
            home = place("home"), work = place("work"), recents = recents,
            driveRatios = prefs.getString("driveRatios", "")!!.split(',').mapNotNull { it.toDoubleOrNull() },
            tomtomKey = SecretBox.open(prefs.getString("tomtomKey", "")!!), hereKey = SecretBox.open(prefs.getString("hereKey", "")!!),
        )
    }

    fun update(change: (Values) -> Values) {
        val v = change(_values.value)
        _values.value = v
        prefs.edit()
            .putString("theme", v.theme.name)
            .putBoolean("voice", v.voice)
            .putBoolean("recordDrives", v.recordDrives)
            .putBoolean("setupDone", v.setupDone)
            .putString("addresses", JSONArray(v.addresses.map { it.toJson() }).toString())
            .putBoolean("avoidMotorways", v.avoidMotorways)
            .putBoolean("avoidTolls", v.avoidTolls)
            .putBoolean("avoidFerries", v.avoidFerries)
            .putString("sectionFrom", v.sectionFrom?.toJson()?.toString())
            .putString("sectionTo", v.sectionTo?.toJson()?.toString())
            .putString("home", v.home?.toJson()?.toString())
            .putString("work", v.work?.toJson()?.toString())
            .putString("driveRatios", v.driveRatios.joinToString(","))
            .putString("recents", JSONArray(v.recents.map { it.toJson() }).toString())
            .putString("tomtomKey", SecretBox.seal(v.tomtomKey))
            .putString("hereKey", SecretBox.seal(v.hereKey))
            .apply()
    }

    /** Puts [p] first in the recent destinations (at most 12, no repeats). */
    fun addRecent(p: SavedPlace) = update { v ->
        v.copy(recents = (listOf(p) + v.recents.filterNot { it.name == p.name && it.area == p.area }).take(12))
    }
}
