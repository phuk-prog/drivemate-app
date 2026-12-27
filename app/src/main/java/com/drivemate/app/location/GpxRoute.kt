package com.drivemate.app.location

import android.util.Xml
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.SavedRoute
import org.xmlpull.v1.XmlPullParser
import java.io.InputStream
import java.util.Locale

/**
 * Routes from and to other map programs. Out of a file come its places: of a long line some along it, for DriveMate to plan the roads
 * between them, so the way can differ from the line in the file.
 */
object GpxRoute {
    private const val MOST_POINTS = 200_000
    private const val ON_THE_WAY = 10

    /** Null: no way in it that can be read. */
    fun read(s: InputStream, fileName: String): SavedRoute? {
        val p = Xml.newPullParser()
        p.setInput(s, null)
        val route = ArrayList<SavedPlace>()
        val track = ArrayList<SavedPlace>()
        val marks = ArrayList<SavedPlace>()
        var title = ""
        var into: ArrayList<SavedPlace>? = null
        var lat = 0.0
        var lon = 0.0
        var label = ""
        var event = p.eventType
        while (event != XmlPullParser.END_DOCUMENT && track.size < MOST_POINTS && route.size < MOST_POINTS) {
            val tag = p.name.orEmpty().substringAfterLast(':')
            if (event == XmlPullParser.START_TAG) when (tag) {
                "rtept", "trkpt", "wpt" -> {
                    val a = p.getAttributeValue(null, "lat")?.toDoubleOrNull()
                    val o = p.getAttributeValue(null, "lon")?.toDoubleOrNull()
                    label = ""
                    if (a != null && o != null && a in -90.0..90.0 && o in -180.0..180.0) {
                        lat = a
                        lon = o
                        into = if (tag == "rtept") route else if (tag == "trkpt") track else marks
                    } else into = null
                }
                "name" -> {
                    val words = p.nextText().trim().take(80)
                    if (into != null) label = words else if (title.isEmpty()) title = words
                }
            } else if (event == XmlPullParser.END_TAG && (tag == "rtept" || tag == "trkpt" || tag == "wpt")) {
                into?.add(SavedPlace(label, "", lat, lon))
                into = null
            }
            event = p.next()
        }
        val all = listOf(route, track, marks).firstOrNull { it.size >= 2 } ?: return null
        val name = title.ifBlank { fileName.substringBeforeLast('.').ifBlank { "Route from a file" } }
        val some = thin(all)
        fun named(x: SavedPlace, words: String) = if (x.name.isBlank()) x.copy(name = words) else x
        return SavedRoute(name, named(some.first(), "Start of $name"), some.drop(1).dropLast(1).mapIndexed { i, x -> named(x, "Point ${i + 1}") }, named(some.last(), "End of $name"))
    }

    /** The ends, and of many between them a few, evenly along the line. */
    private fun thin(all: List<SavedPlace>): List<SavedPlace> {
        if (all.size <= ON_THE_WAY + 2) return all
        val along = DoubleArray(all.size)
        for (i in 1 until all.size) along[i] = along[i - 1] + com.drivemate.app.ui.near(all[i - 1].lat, all[i - 1].lon, all[i].lat, all[i].lon)
        val out = arrayListOf(all.first())
        var k = 1
        for (n in 1..ON_THE_WAY) {
            val want = along.last() * n / (ON_THE_WAY + 1)
            while (k < all.size - 2 && along[k] < want) k++
            if (all[k] != out.last()) out += all[k]
        }
        return out + all.last()
    }

    /** The places of [r] as a GPX route. */
    fun write(r: SavedRoute): String = buildString {
        fun x(s: String) = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
        append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"DriveMate\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<rte><name>${x(r.name)}</name>\n")
        for (p in listOfNotNull(r.from) + r.stops + r.to) append("<rtept lat=\"%.6f\" lon=\"%.6f\"><name>%s</name></rtept>\n".format(Locale.UK, p.lat, p.lon, x(p.name)))
        append("</rte>\n</gpx>\n")
    }
}
