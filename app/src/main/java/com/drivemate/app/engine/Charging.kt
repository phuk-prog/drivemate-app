package com.drivemate.app.engine

import android.content.res.AssetManager
import com.drivemate.app.data.EvRange
import com.drivemate.app.data.METRES_PER_MILE
import com.drivemate.app.data.SavedPlace
import java.io.File
import java.io.IOException

/** Where to charge on a long drive. From the map's own chargers and the driver's own figures: an estimate, all of it. */
object Charging {
    /** [seen]: the day somebody last looked at it for the map, or "". [spare]: another one near it. */
    class Stop(val place: SavedPlace, val network: String, val kw: Int, val cars: Int, val seen: String, val arrivePct: Int, val leavePct: Int, val minutes: Int, val spare: SavedPlace?)
    enum class State { NotNeeded, Planned, NoWay }
    class Plan(val state: State, val endPct: Int, val driveS: Double, val chargeS: Double, val stops: List<Stop>) {
        val places: List<SavedPlace> get() = stops.map { it.place }
    }

    internal fun bytes(assets: AssetManager, newer: File?, name: String): ByteArray =
        newer?.let { File(it, name) }?.takeIf { it.exists() }?.readBytes() ?: assets.open("roadside/$name").use { it.readBytes() }

    /** From [newer] when it has the file, else the one in the app. Off the main thread. */
    fun load(assets: AssetManager, newer: File?) {
        Engine.version // loads the native library
        runCatching { nativeLoad(bytes(assets, newer, "uk-chargers.tsv")) }
    }

    /** Some seconds for a long trip: off the main thread. */
    @Throws(IOException::class)
    fun plan(core: RoutingCore, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, headingDeg: Double, avoid: Int, ev: EvRange): Plan {
        val plug = when (ev.plug) { EvRange.Plug.Any -> -1; EvRange.Plug.Ccs -> 0; EvRange.Plug.Chademo -> 1; EvRange.Plug.Type2 -> 2 }
        val lines = nativePlan(core.nativeHandle, doubleArrayOf(fromLat, fromLon, toLat, toLon, headingDeg), avoid,
            doubleArrayOf(ev.fullMiles * METRES_PER_MILE, ev.chargePct / 100.0, ev.reservePct / 100.0, plug.toDouble(), ev.batteryKwh.toDouble(), ev.mostKw.toDouble())).map { it.split('\t') }
        fun pct(s: String) = Math.round(s.toDouble() * 100).toInt()
        val head = lines.first()
        return Plan(State.entries[head[0].toDouble().toInt()], pct(head[1]), head[2].toDouble(), head[3].toDouble(), lines.drop(1).map { f ->
            val kw = f[4].toDouble().toInt()
            Stop(SavedPlace(f[2].ifBlank { f[3] }.ifBlank { "Charger" }, "$kw kW" + if (f[3].isBlank() || f[3] == f[2]) "" else ", ${f[3]}", f[0].toDouble(), f[1].toDouble()), f[3], kw, f[5].toInt(), f[6], pct(f[7]), pct(f[8]),
                Math.ceil(f[9].toDouble()).toInt(), if (f.size < 13) null else SavedPlace(f[12].ifBlank { "Another charger" }, "", f[10].toDouble(), f[11].toDouble()))
        })
    }

    @JvmStatic private external fun nativeLoad(text: ByteArray): Int
    @JvmStatic private external fun nativePlan(core: Long, at: DoubleArray, avoid: Int, battery: DoubleArray): Array<String>
}
