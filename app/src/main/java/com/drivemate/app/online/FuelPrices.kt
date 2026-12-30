package com.drivemate.app.online

import com.drivemate.app.data.Vehicle
import com.drivemate.app.engine.Engine
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.util.zip.GZIPInputStream

/**
 * What fuel costs at every filling station in the UK. The whole list is fetched at once (some 200 KB, from Drivemate-map's release), so nobody
 * learns where the driver is, and it is kept on the phone. Nothing is shown from a list that is more than two days old.
 *
 * Contains public sector information licensed under the Open Government Licence v3.0. Data via fuelpricetoday.co.uk.
 */
class FuelPrices(folder: File, private val now: () -> Long = System::currentTimeMillis) {
    /** [pence]: a litre of E10, E5 and ordinary diesel; NaN: not sold, or not known. */
    class Station(val lat: Double, val lon: Double, val name: String, val pence: DoubleArray, val membersOnly: Boolean) {
        fun of(f: Vehicle.Fuel): Double? = pence[if (f == Vehicle.Fuel.Diesel) 2 else 0].takeIf { !it.isNaN() }
    }

    private class Prices(val madeMs: Long, /** From south to north. */ val stations: List<Station>)

    private val file = File(folder, "uk-fuel.tsv.gz")
    @Volatile private var prices: Prices? = null
    @Volatile private var triedMs = 0L
    @Volatile private var read = false

    /** Fetches a new list when the one there is has got old. Call off the main thread. */
    @Synchronized
    fun refresh() {
        if (!read) { read = true; if (file.exists()) prices = runCatching { read(file) }.getOrNull() }
        val t = now()
        if (t - (prices?.madeMs ?: 0) < FRESH_MS || t - triedMs < AGAIN_MS) return
        triedMs = t
        val part = File(file.path + ".partial")
        try {
            val c = URL(ADDRESS).openConnection() as HttpURLConnection
            c.connectTimeout = 15_000
            c.readTimeout = 30_000
            c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
            try {
                if (c.responseCode != 200) throw IOException("Fuel prices: ${c.responseCode}")
                c.inputStream.use { i ->
                    part.outputStream().use { o ->
                        val buf = ByteArray(1 shl 14)
                        var all = 0
                        while (true) {
                            val n = i.read(buf)
                            if (n < 0) break
                            all += n
                            if (all > MOST_BYTES) throw IOException("Fuel prices: too big")
                            o.write(buf, 0, n)
                        }
                    }
                }
            } finally {
                c.disconnect()
            }
            val new = read(part)
            if (!part.renameTo(file)) throw IOException("Fuel prices: not saved")
            prices = new
        } catch (_: IOException) {
            part.delete() // the list there is does until next time
        } catch (_: RuntimeException) {
            part.delete()
        }
    }

    /** From the phone alone, for a moment when nothing may be fetched. */
    @Synchronized
    fun readKept() { if (!read) { read = true; if (file.exists()) prices = runCatching { read(file) }.getOrNull() } }

    /** The station at a place of the map; null: none is known there, or the list is old. */
    fun at(lat: Double, lon: Double): Station? {
        val p = prices?.takeIf { now() - it.madeMs < OLD_MS } ?: return null
        val reach = NEAR_M / 111_000.0
        var i = p.stations.binarySearchBy(lat - reach) { it.lat }.let { if (it < 0) -it - 1 else it }
        var best: Station? = null
        var least = NEAR_M
        while (i < p.stations.size && p.stations[i].lat <= lat + reach) {
            val s = p.stations[i++]
            if (kotlin.math.abs(s.lon - lon) > 0.004) continue
            val d = Engine.distanceM(lat, lon, s.lat, s.lon)
            if (d < least) { least = d; best = s }
        }
        return best
    }

    /** What this fuel usually costs round about: the middle price within some ten miles. Null: too few are known. */
    fun usual(lat: Double, lon: Double, fuel: Vehicle.Fuel): Double? {
        val p = prices?.takeIf { now() - it.madeMs < OLD_MS } ?: return null
        val all = p.stations.filter { kotlin.math.abs(it.lat - lat) < 0.15 && kotlin.math.abs(it.lon - lon) < 0.25 }.mapNotNull { it.of(fuel) }.sorted()
        return if (all.size < 3) null else all[all.size / 2]
    }

    /** Pence a litre at a place of the map, for this fuel. */
    fun pence(lat: Double, lon: Double, fuel: Vehicle.Fuel): Double? = at(lat, lon)?.of(fuel)

    companion object {
        private const val ADDRESS = "https://github.com/phuk-prog/Drivemate-map/releases/download/fuel-latest/uk-fuel.tsv.gz"
        private const val FRESH_MS = 6 * 3_600_000L
        private const val AGAIN_MS = 30 * 60_000L
        private const val OLD_MS = 48 * 3_600_000L
        private const val MOST_BYTES = 4_000_000
        /** The map's place for a station and the owner's own are not the same spot. */
        private const val NEAR_M = 160.0

        fun text(pence: Double): String = "%.1fp".format(java.util.Locale.UK, pence)

        private fun read(f: File): Prices = GZIPInputStream(f.inputStream()).bufferedReader().use { r ->
            val head = r.readLine().orEmpty().split('\t')
            if (head.size < 2 || head[0] != "DMFUEL01") throw IOException("Not a list of fuel prices")
            Prices(head[1].toLong() * 1000, r.lineSequence().mapNotNull { l ->
                val x = l.split('\t')
                if (x.size < 7) return@mapNotNull null
                val lat = x[0].toDoubleOrNull() ?: return@mapNotNull null
                val lon = x[1].toDoubleOrNull() ?: return@mapNotNull null
                Station(lat, lon, x[2], DoubleArray(3) { k -> x[3 + k].toDoubleOrNull()?.takeIf { it in 80.0..300.0 } ?: Double.NaN }, 'c' in x[6])
            }.sortedBy { it.lat }.toList())
        }
    }
}
