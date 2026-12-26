package com.drivemate.app.engine

import android.content.res.AssetManager
import java.io.File

/** Ways in at large places, where OpenStreetMap has them: a hospital's main door, a car park's entrance. */
object Doors {
    class Door(val kind: Kind, val lat: Double, val lon: Double)
    enum class Kind { Main, Cars, Public }

    /** From [newer] when it has the file, else the one in the app. Off the main thread. */
    fun load(assets: AssetManager, newer: File?) {
        Engine.version // loads the native library
        runCatching { nativeLoad(Charging.bytes(assets, newer, "uk-doors.tsv")) }
    }

    /** The best first; empty when none is known, or all of them are so near the middle that it does not matter. */
    fun of(name: String, lat: Double, lon: Double): List<Door> {
        val v = nativeOf(name, lat, lon)
        val all = (0 until v.size / 3).map { Door(when (v[3 * it + 2].toInt().toChar()) { 'm' -> Kind.Main; 'c' -> Kind.Cars; else -> Kind.Public }, v[3 * it], v[3 * it + 1]) }
        return if (all.any { Engine.distanceM(lat, lon, it.lat, it.lon) > WORTH_M }) all else emptyList()
    }

    private const val WORTH_M = 40.0

    @JvmStatic private external fun nativeLoad(text: ByteArray): Int
    @JvmStatic private external fun nativeOf(name: String, lat: Double, lon: Double): DoubleArray
}
