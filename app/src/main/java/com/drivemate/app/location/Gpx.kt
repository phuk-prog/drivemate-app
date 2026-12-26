package com.drivemate.app.location

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.time.Instant

/** A recorded drive ([TraceRecorder]) as a GPX track, which other map programs read. Made on the phone, and only when the driver asks. */
object Gpx {
    /** Beside the log, so that it can be shared the same way. Null when there is nothing in it. */
    suspend fun of(csv: File): File? = withContext(Dispatchers.IO) {
        runCatching {
            // The log's clock counts from when the phone was switched on; its last line was written when the file was.
            val rows = csv.useLines { l -> l.drop(1).mapNotNull { r -> r.split(',').takeIf { it.size >= 5 }?.map { it.toDoubleOrNull() ?: Double.NaN }?.takeIf { it[0].isFinite() && it[1].isFinite() && it[2].isFinite() } }.toList() }
            if (rows.isEmpty()) return@runCatching null
            val end = csv.lastModified()
            val to = File(csv.path.removeSuffix(".csv") + ".gpx")
            to.bufferedWriter().use { w ->
                w.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"DriveMate\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><trkseg>\n")
                for (r in rows) {
                    val at = Instant.ofEpochMilli(end - ((rows.last()[0] - r[0]) * 1000).toLong())
                    w.write("<trkpt lat=\"${r[1]}\" lon=\"${r[2]}\"><time>$at</time></trkpt>\n")
                }
                w.write("</trkseg></trk>\n</gpx>\n")
            }
            to
        }.getOrNull()
    }
}
