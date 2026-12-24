package com.drivemate.app.online

import com.drivemate.app.online.TrafficLayer.TileId
import java.io.IOException

/**
 * Traffic on the roads around the car, a tile at a time. Fetches only the tiles it lacks or that have got old,
 * and never shows old traffic as if it were live. Call [refresh] off the main thread, from one place.
 */
class RoadTraffic(private val now: () -> Long, private val fetch: (TileId) -> ByteArray, private val stretch: () -> Int = { 1 }) {
    private class Kept(val roads: DoubleArray, val at: Long)

    private val kept = HashMap<TileId, Kept>()
    private var waitUntil = 0L

    /** The troubled roads round about, as [TrafficLayer.readTile] gives them. */
    fun refresh(lat: Double, lon: Double): DoubleArray {
        val wanted = TrafficLayer.tilesAround(lat, lon)
        kept.entries.removeAll { (id, k) -> id !in wanted || now() - k.at > GONE_MS }
        for (id in wanted) {
            if (now() < waitUntil) break
            val k = kept[id]
            if (k != null && now() - k.at < FRESH_MS * stretch()) continue
            try {
                kept[id] = Kept(TrafficLayer.readTile(fetch(id), id), now())
            } catch (e: Http.Refused) {
                // The key is refused or has had its share for now: asking again at once will not help.
                waitUntil = now() + (if (e.code == 401 || e.code == 403) REFUSED_MS else BUSY_MS)
            } catch (e: KeyUse.Waiting) {
                break
            } catch (_: IOException) {
                waitUntil = now() + BUSY_MS / 4 // no signal
            }
        }
        val all = wanted.mapNotNull { kept[it]?.roads }
        val out = DoubleArray(all.sumOf { it.size })
        var at = 0
        for (r in all) {
            r.copyInto(out, at)
            at += r.size
        }
        return out
    }

    fun clear() = kept.clear()

    companion object {
        const val FRESH_MS = 150_000L
        /** After this with no news, a road's colour is taken off. */
        const val GONE_MS = 600_000L
        const val BUSY_MS = 60_000L
        const val REFUSED_MS = 600_000L
    }
}
