package com.drivemate.app.routing

import android.content.Context
import android.util.AtomicFile
import com.drivemate.app.data.SavedPlace
import org.json.JSONObject
import java.io.File

/**
 * The drive under way, kept on the phone so that it can go on after the app was closed by a crash, by Android or by a restart
 * of the phone. Written whole or not at all, every ten seconds and when something about the drive changes; gone when the drive ends.
 * It never leaves the phone.
 */
class TripKeeper(context: Context, private val now: () -> Long = System::currentTimeMillis) {
    data class Trip(
        val to: SavedPlace, /** A stop still to be made, on the way. */ val stop: SavedPlace?, val avoid: Int, val startedMs: Long, val savedMs: Long,
        val lat: Double, val lon: Double,
        /** An average speed was being measured. After a break it cannot be proved any more, so it starts again. */
        val measuring: Boolean = false,
    )

    private val file = AtomicFile(File(context.filesDir, "trip.json"))

    fun save(t: Trip) {
        val o = JSONObject().put("v", VERSION).put("to", t.to.toJson()).put("avoid", t.avoid).put("started", t.startedMs).put("saved", t.savedMs)
            .put("lat", t.lat).put("lon", t.lon).put("measuring", t.measuring)
        t.stop?.let { o.put("stop", it.toJson()) }
        runCatching {
            val out = file.startWrite()
            runCatching { out.write(o.toString().toByteArray()) }.onSuccess { file.finishWrite(out) }.onFailure { file.failWrite(out) }
        }
    }

    /** The drive that was cut off, or null: none, too long ago, damaged, or from another version. */
    fun left(): Trip? = runCatching {
        val o = JSONObject(String(file.readFully()))
        if (o.getInt("v") != VERSION) return@runCatching null
        Trip(SavedPlace.fromJson(o.getJSONObject("to")), o.optJSONObject("stop")?.let(SavedPlace::fromJson), o.getInt("avoid"), o.getLong("started"), o.getLong("saved"),
            o.getDouble("lat"), o.getDouble("lon"), o.optBoolean("measuring"))
            .takeIf { now() - it.savedMs in 0..STILL_GOOD_MS }
    }.getOrNull()

    fun forget() = file.delete()

    companion object {
        private const val VERSION = 1

        /** Longer ago than this the driver has stopped somewhere: a drive is not started by itself. */
        const val STILL_GOOD_MS = 30 * 60_000L
    }
}
