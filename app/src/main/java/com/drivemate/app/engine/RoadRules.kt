package com.drivemate.app.engine

import android.content.res.AssetManager
import com.drivemate.app.data.RouteCharge
import com.drivemate.app.data.RouteLimit
import com.drivemate.app.data.Vehicle
import java.io.File
import java.time.LocalDateTime

/** Limits, bans, timed closures, charging zones and tolls, for the vehicle that is driven. One set for the whole app, as with live trouble. */
object RoadRules {
    @Volatile private var loaded = false
    private var used: List<Any>? = null

    @Synchronized
    fun load(assets: AssetManager): Boolean {
        if (!loaded) loaded = runCatching { nativeLoad(assets.open("rules/uk-rules.tsv").use { it.readBytes() }) }.getOrDefault(false)
        return loaded
    }

    /** Finds the roads in this map: seconds the first time, kept in [folder] after that. Off the main thread. */
    @Synchronized
    fun bind(core: RoutingCore, folder: File) = loaded && nativeBind(core.nativeHandle, File(folder, "rules.bin").path)

    /**
     * From now on routes are for [v], starting about here and now. False: its limits cannot be looked up (yet), and routes do not keep to them. Does nothing when that is what it was. A car goes without the rules
     * until they are bound: for the others that is worth waiting for.
     */
    @Synchronized
    fun use(core: RoutingCore, folder: File, v: Vehicle, lat: Double, lon: Double, at: LocalDateTime = LocalDateTime.now()): Boolean {
        if (!loaded || (!v.kind.sized && !nativeBound(core.nativeHandle))) return false
        if (!bind(core, folder)) return false
        val now = listOf(core.nativeHandle, v, Math.round(lat * 20), Math.round(lon * 12), minute(at) / 10)
        if (now == used) return true
        nativeUse(core.nativeHandle, v.kind.code, v.heightM, v.widthM, v.lengthM, v.weightT, v.isClean, v.avoidZones, lat, lon, minute(at), v.axleT)
        used = now
        return true
    }

    fun minute(at: LocalDateTime): Int = (at.dayOfWeek.value - 1) * 1440 + at.hour * 60 + at.minute
    fun day(at: LocalDateTime): Int = at.monthValue * 100 + at.dayOfMonth

    internal fun charges(lines: Array<String>): List<RouteCharge> = lines.filter { it[0] == 'C' }.map { l -> l.split('\t').let { RouteCharge(it[1], it[2].toInt(), it[3].toInt(), it[4] == "1", it[5], it.getOrNull(6)?.toDoubleOrNull() ?: 0.0) } }
    internal fun limits(lines: Array<String>): List<RouteLimit> = lines.filter { it[0] == 'L' }.map { l -> l.split('\t').let { RouteLimit(it[1][0], it[2].toDouble(), it[3] == "1", it[4].toDouble()) } }

    /** When the prices were last looked up, and the map the limits are from. */
    fun dates(): Pair<String, String> = nativeDates().let { it[0] to it[1] }

    @JvmStatic private external fun nativeLoad(text: ByteArray): Boolean
    @JvmStatic private external fun nativeBind(core: Long, cache: String): Boolean
    @JvmStatic private external fun nativeBound(core: Long): Boolean
    @JvmStatic private external fun nativeUse(core: Long, kind: Int, h: Double, w: Double, l: Double, t: Double, clean: Boolean, avoid: Boolean, lat: Double, lon: Double, minute: Int, axle: Double)
    @JvmStatic private external fun nativeDates(): Array<String>
}
