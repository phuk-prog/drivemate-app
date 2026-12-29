package com.drivemate.app.map

import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Search
import com.drivemate.app.online.FuelPrices
import com.drivemate.app.online.NearbyKind
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** Fuel, parking, charging and services on the map that is looked at before setting off, from the search file on the phone. Never while driving. */
class PlacesRound(private val map: MapEngine, private val look: (kinds: List<String>, lat: Double, lon: Double, radiusM: Double, most: Int) -> List<Search.Result>, private val pence: (Double, Double) -> Double?) {
    @Volatile private var shown = emptyList<MapPlace>()

    /** Keeps them up with what the map shows, until it is stopped; then they go. */
    suspend fun run() {
        var lat = Double.NaN
        var lon = 0.0
        var reach = 0.0
        try {
            while (true) {
                delay(700)
                val w = map.width
                val h = map.height
                if (w <= 0 || h <= 0) continue
                val mid = map.pointAt(w / 2f, h / 2f) ?: continue
                val side = map.pointAt(0f, h / 2f) ?: continue
                val r = Engine.distanceM(mid[0], mid[1], side[0], side[1]) * 1.6
                if (r > MOST_M) { // the whole county: too many to be of use
                    if (shown.isNotEmpty()) show(emptyList())
                    lat = Double.NaN
                    continue
                }
                if (!lat.isNaN() && Engine.distanceM(mid[0], mid[1], lat, lon) < reach * 0.35 && r in reach * 0.7..reach * 1.3) continue
                val found = withContext(Dispatchers.IO) {
                    KINDS.flatMap { (kind, mark, most) ->
                        look(kind.offlineKinds, mid[0], mid[1], r * 1.4, most).map { p ->
                            MapPlace(mark, p.name.ifBlank { kind.label }, p.area.substringAfter(" \u00B7 "), p.lat, p.lon, if (mark == RouteMarkers.FUEL) pence(p.lat, p.lon)?.let(FuelPrices::text).orEmpty() else "")
                        }
                    }
                }
                lat = mid[0]; lon = mid[1]; reach = r
                show(found)
            }
        } finally {
            show(emptyList())
        }
    }

    private fun show(l: List<MapPlace>) {
        shown = l
        map.setPlaces(l)
    }

    /** The one under a finger at (x, y), or null. */
    fun under(x: Float, y: Float, withinPx: Float): MapPlace? {
        val l = shown
        if (l.isEmpty()) return null
        val at = map.screenAt(DoubleArray(l.size * 2) { if (it % 2 == 0) l[it / 2].lat else l[it / 2].lon }) ?: return null
        return l.indices.map { it to kotlin.math.hypot(at[2 * it] - x, at[2 * it + 1] - y) }.filter { it.second <= withinPx }.minByOrNull { it.second }?.let { l[it.first] }
    }

    private companion object {
        const val MOST_M = 9_000.0
        val KINDS = listOf(
            Triple(NearbyKind.Fuel, RouteMarkers.FUEL, 14), Triple(NearbyKind.Rest, RouteMarkers.SERVICES, 4),
            Triple(NearbyKind.Charging, RouteMarkers.CHARGING, 10), Triple(NearbyKind.Parking, RouteMarkers.PARKING, 14),
        )
    }
}
