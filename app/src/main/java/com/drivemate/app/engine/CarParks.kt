package com.drivemate.app.engine

import android.content.Context
import java.io.File

/** Car parks and where cars go in: from OpenStreetMap, with the app and newer with the routing data (dm::CarParks). */
object CarParks {
    /** A way into a car park. [lat], [lon]: on its edge; [toLat], [toLon]: some metres further in, where to drive to. [sure]: a road goes in there; else it is only the nearest road. */
    class Gate(val lat: Double, val lon: Double, val toLat: Double, val toLon: Double, val sure: Boolean)

    /** [own]: the place asked for stands in it or right beside it. [fee]: 0 not known, 1 free, 2 to be paid. The first of [gates] is the quickest. */
    class Park(val name: String, val own: Boolean, val customers: Boolean, val fee: Int, val offM: Double, val gates: List<Gate>)

    const val FILE = "uk-parks.dmpark"

    /** Opens the newest file there is; the path for the maps, or null. Off the main thread. */
    fun load(context: Context, folder: File): File? {
        Engine.version // loads the native library
        val newer = File(folder, FILE)
        if (newer.exists() && nativeOpen(newer.path)) return newer
        // The one in the app has to be a file of its own to be read in place. Once for each version of the app.
        val own = File(context.noBackupFilesDir, FILE)
        val made = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime
        if (!own.exists() || own.lastModified() < made) runCatching {
            val part = File(own.path + ".part")
            context.assets.open("roadside/$FILE").use { from -> part.outputStream().use { from.copyTo(it) } }
            part.renameTo(own)
        }
        return own.takeIf { it.exists() && nativeOpen(it.path) }
    }

    /** The likeliest first; empty when none is known. Off the main thread: it plans a way to each way in. */
    fun near(core: RoutingCore, lat: Double, lon: Double, fromLat: Double, fromLon: Double): List<Park> {
        val names = ArrayList<String>()
        val r = nativeFor(core.nativeHandle, lat, lon, fromLat, fromLon) ?: return emptyList()
        val v = r[0] as DoubleArray
        (r[1] as Array<*>).forEach { names += String(it as ByteArray, Charsets.UTF_8) }
        val out = ArrayList<Park>()
        var i = 0
        while (i + 5 <= v.size) {
            val n = v[i + 4].toInt()
            val gates = (0 until n).map { k -> (i + 5 + 5 * k).let { Gate(v[it], v[it + 1], v[it + 2], v[it + 3], v[it + 4] > 0) } }
            out += Park(names.getOrElse(out.size) { "" }, v[i] > 0, v[i + 1] > 0, v[i + 2].toInt(), v[i + 3], gates)
            i += 5 + 5 * n
        }
        return out
    }

    @JvmStatic private external fun nativeOpen(path: String): Boolean
    @JvmStatic private external fun nativeFor(core: Long, lat: Double, lon: Double, fromLat: Double, fromLon: Double): Array<Any>?
}
