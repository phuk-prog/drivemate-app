package com.drivemate.app.online

/** A place found online. */
data class OnlinePlace(
    val name: String,
    val area: String,
    val lat: Double,
    val lon: Double,
    val distanceM: Double,
    /** EV charging: the provider's id for live availability, or null. */
    val chargingId: String? = null,
    val source: String,
)

/** Live traffic along a route, from a provider. */
data class TrafficResult(
    val travelS: Double,
    val noTrafficS: Double,
    val delayS: Double,
    /** The provider's route points (lat, lon, ...), and its slow pieces between them. */
    val points: DoubleArray,
    val starts: IntArray,
    val ends: IntArray,
    val levels: IntArray,
)

/** Something wrong on a road, from a provider: its line (lat, lon, ...), TomTom's category number and the delay. */
class OnlineIncident(val points: DoubleArray, val category: Int, val delayS: Double)

/** EV charging points free now. */
data class ChargingNow(val available: Int, val total: Int, val kinds: List<String>)

/** What kind of nearby place to look for, offline (OpenStreetMap, in the search file) and online. */
enum class NearbyKind(val label: String, val offlineKinds: List<String>, val tomtomCategories: String, val hereCategories: String) {
    Fuel("Fuel", listOf("Petrol station"), "7311", "700-7600-0116"),
    Parking("Parking", listOf("Car park"), "7369,7313", "800-8500-0000"),
    Charging("Charging", listOf("EV charging"), "7309", "700-7600-0322"),
}

/** The online extras with whichever keys the driver gave: TomTom first, HERE for search if that is the only key. */
class Online(private val tomtomKey: () -> String, private val hereKey: () -> String) {
    private fun tomtom() = tomtomKey().takeIf { it.isNotBlank() }?.let { TomTom(it.trim()) }
    private fun here() = hereKey().takeIf { it.isNotBlank() }?.let { Here(it.trim()) }

    val canSearch: Boolean get() = tomtom() != null || here() != null
    val canTraffic: Boolean get() = tomtom() != null

    /** Online search (call off the main thread); empty when no key or no signal. */
    fun search(q: String, lat: Double?, lon: Double?): List<OnlinePlace> =
        runCatching { tomtom()?.search(q, lat, lon) ?: here()?.search(q, lat, lon) }.getOrNull().orEmpty()

    fun nearby(kind: NearbyKind, lat: Double, lon: Double): List<OnlinePlace> =
        runCatching { tomtom()?.nearby(kind, lat, lon) ?: here()?.nearby(kind, lat, lon) }.getOrNull().orEmpty()

    fun chargingNow(id: String): ChargingNow? = runCatching { tomtom()?.chargingNow(id) }.getOrNull()

    /** Traffic on the roads in one tile. Throws when it cannot be had, so the caller can wait before asking again. */
    fun roadTraffic(t: TrafficLayer.TileId): ByteArray = (tomtom() ?: throw java.io.IOException("No key")).roadTraffic(t)

    /** What is wrong on the roads in a box (at most 10,000 square km), or null when it cannot be had. */
    fun incidents(south: Double, west: Double, north: Double, east: Double): List<OnlineIncident>? =
        runCatching { tomtom()?.incidents(south, west, north, east) }.getOrNull()

    /** Traffic along our route, or null (no TomTom key, no signal, or TomTom could not follow the route). */
    fun traffic(latLon: DoubleArray): TrafficResult? = runCatching { tomtom()?.traffic(latLon) }.getOrNull()
}
