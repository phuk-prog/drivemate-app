package com.drivemate.app.location

import android.location.Location
import java.io.File
import java.io.Writer

/**
 * Writes the raw GPS fixes of a session to a CSV the replay tools can read
 * (engine `drive_eval traces`: the first seven columns, the same as the scorecard's
 * recorded drives). Files stay in the app's private storage until the driver shares one.
 */
class TraceRecorder(private val dir: File) {
    private var out: Writer? = null

    /** Opens a new file for this session. */
    fun start() {
        dir.mkdirs()
        val f = File(dir, "drive-${System.currentTimeMillis()}.csv")
        out = f.bufferedWriter().also { it.write("t,lat,lon,acc,speed,bearing,fix\n") }
    }

    /** One raw fix. Unknown speed or bearing is written as NaN, which the replay reads as missing. */
    fun fix(loc: Location) {
        val w = out ?: return
        val acc = if (loc.hasAccuracy()) loc.accuracy.toDouble() else Double.NaN
        val speed = if (loc.hasSpeed()) loc.speed.toDouble() else Double.NaN
        val bearing = if (loc.hasBearing()) loc.bearing.toDouble() else Double.NaN
        w.write("${loc.elapsedRealtimeNanos / 1e9},${loc.latitude},${loc.longitude},$acc,$speed,$bearing,1\n")
        w.flush()
    }

    fun stop() {
        out?.close()
        out = null
    }

    companion object {
        const val DIR = "traces"
        const val AUTHORITY = "com.drivemate.app.traces"

        /** The newest log in [dir], or null. */
        fun latest(dir: File): File? = dir.listFiles { f -> f.name.endsWith(".csv") }?.maxByOrNull { it.lastModified() }
    }
}
