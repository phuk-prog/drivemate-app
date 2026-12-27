package com.drivemate.app.data

import com.drivemate.app.location.TraceRecorder
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/**
 * What DriveMate keeps on this phone, in words, and as a file for the driver to read or send. The file has no key in it, not even part of
 * one, and no place: names, streets and positions are counted, not written, unless the driver asks for them.
 */
object PrivacyReport {
    /** One kind of thing that is kept, and how much of it. [clear]: throws it away. */
    class Kept(val name: String, val amount: String, val clear: (() -> Unit)?)

    fun files(dir: File, vararg ends: String): List<File> = dir.listFiles { f -> ends.any { f.name.endsWith(it) } }?.toList().orEmpty()

    /** [withPlaces]: Home, Work and the others by name and position. Never the default. */
    fun export(v: Settings.Values, traces: File, arrivals: Int, mistakes: Int, reviews: Int, withPlaces: Boolean): String {
        fun key(k: String) = if (k.isBlank()) "not set" else "set (left out)"
        val o = JSONObject()
            .put("about", "What DriveMate keeps on this phone. Keys are never in here." + if (withPlaces) "" else " Places are counted, not named.")
            .put("settings", JSONObject().put("theme", v.theme.name).put("distances", if (v.kilometres) "kilometres" else "miles").put("voice", if (!v.voice) "mute" else if (v.alertsOnly) "alerts only" else if (v.brief) "brief" else "all")
                .put("avoidMotorways", v.avoidMotorways).put("avoidTolls", v.avoidTolls).put("avoidFerries", v.avoidFerries).put("avoidUnpaved", v.avoidUnpaved).put("avoidHard", v.avoidHard).put("vehicle", v.vehicle.toJson()).put("range", v.ev.toJson()))
            .put("online", JSONObject().put("offlineOnly", v.offlineOnly).put("traffic", v.onlineTraffic).put("search", v.onlineSearch).put("chargers", v.onlineChargers).put("weather", v.weather).put("londonNews", v.londonNews).put("satellite", v.layers.satellite).put("shareReports", v.shareReports).put("reportsServer", v.reportsServer)
                .put("tomtomKey", key(v.tomtomKey)).put("hereKey", key(v.hereKey)).put("nationalHighwaysKey", key(v.highwaysKey)))
            .put("places", JSONObject().put("home", v.home != null).put("work", v.work != null).put("recent", v.recents.size).put("addresses", v.addresses.size).put("favourites", v.favourites.size).put("carsLeft", v.carsLeft.size).put("stoppedAt", v.stoppedAt.size))
            .put("cars", v.cars.size).put("drivesLearnedFrom", v.driveRatios.size).put("arrivalTimes", arrivals).put("placesMarked", mistakes).put("roadAnswers", reviews)
            .put("recordedDrives", files(traces, ".csv", ".jsonl", ".json").size)
        if (withPlaces) o.put("placesInFull", JSONObject().put("home", v.home?.toJson()).put("work", v.work?.toJson())
            .put("recent", JSONArray(v.recents.map { it.toJson() })).put("addresses", JSONArray(v.addresses.map { it.toJson() })).put("favourites", JSONArray(v.favourites.map { it.toJson() })).put("carsLeft", JSONArray(v.carsLeft.values.map { it.place.toJson() })).put("stoppedAt", JSONArray(v.stoppedAt.map { it.toJson() })))
        return o.toString(2)
    }

    /** Written where the share sheet can take it from. */
    fun write(filesDir: File, text: String): File = File(filesDir, TraceRecorder.DIR).apply { mkdirs() }.let { File(it, "drivemate-data.txt") }.also { it.writeText(text) }
}
