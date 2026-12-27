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
    /** What each piece costs, in seconds (0 when not said). */
    val delays: DoubleArray = DoubleArray(starts.size),
)

/** Something wrong on a road, from a provider: its line (lat, lon, ...), TomTom's category number and the delay. */
class OnlineIncident(val points: DoubleArray, val category: Int, val delayS: Double)

/** Speed limits (in mph) and lanes along a route, from a provider: pieces between two of its [points] (lat, lon, ...). */
class RoadFacts(
    val points: DoubleArray, val limits: List<Piece>, val lanes: List<Piece>,
    /** What else it says, each with its [Piece.kind]; [asked]: about what it was asked and has answered (1 tolls, 2 unpaved, 4 road numbers). */
    val roads: List<Piece> = emptyList(), val asked: Int = 0,
) {
    /** [lanes]: "left|through;right*right", left to right; on the lanes to use, * and the arrow to follow. */
    class Piece(val start: Int, val end: Int, val mph: Int = 0, val lanes: String = "", /** The engine's FactStretch::Kind: 1 toll, 2 unpaved, 3 a number, in [text]. */ val kind: Int = 0, val text: String = "")
}

/** EV charging points free now. */
data class ChargingNow(val available: Int, val total: Int, val kinds: List<String>)

/** What kind of nearby place to look for, offline (OpenStreetMap, in the search file) and online. */
enum class NearbyKind(val label: String, val offlineKinds: List<String>, val tomtomCategories: String, val hereCategories: String) {
    Fuel("Fuel", listOf("Petrol station"), "7311", "700-7600-0116"),
    Parking("Parking", listOf("Car park"), "7369,7313", "800-8500-0000"),
    Charging("Charging", listOf("EV charging"), "7309", "700-7600-0322"),
    // From our own map only: no code of an online provider has been checked for these.
    Food("Food", listOf("Restaurant", "Café", "Fast food", "Pub"), "", ""),
    Rest("Services", listOf("Services"), "", ""),
    Shops("Supermarkets", listOf("Supermarket"), "", ""),
    Garage("Garages", listOf("Garage"), "", "");

    val online: Boolean get() = tomtomCategories.isNotEmpty()
}

/** The online extras with whichever keys the driver gave: TomTom first, HERE for search if that is the only key. */
class Online(
    private val tomtomKey: () -> String, private val hereKey: () -> String, private val tomtom: (String) -> TomTom = { TomTom(it) },
    val use: KeyUse = KeyUse(),
    /** Whether the driver wants the free news for London, which needs no key. */
    private val london: () -> Boolean = { false }, private val tfl: Tfl = Tfl(),
    /** The driver's own key for National Highways' closures, or "". */
    private val highwaysKey: () -> String = { "" }, private val highways: (String) -> NationalHighways = { NationalHighways(it) },
    /** What the driver allows. Asked before every request, so that a switch works at once. */
    private val allows: (Purpose) -> Boolean = { true },
) {
    enum class Purpose { Traffic, Search, Chargers, Pictures }

    private fun tomtom() = tomtomKey().takeIf { it.isNotBlank() }?.let { tomtom(it.trim()) }
    private fun here() = hereKey().takeIf { it.isNotBlank() }?.let { Here(it.trim()) }

    val canSearch: Boolean get() = allows(Purpose.Search) && (tomtom() != null || here() != null)
    val canTraffic: Boolean get() = allows(Purpose.Traffic) && tomtom() != null
    val canChargers: Boolean get() = allows(Purpose.Chargers) && tomtom() != null
    val canPictures: Boolean get() = allows(Purpose.Pictures) && tomtom() != null

    /** The ground from above. Throws when it cannot be had. */
    fun picture(z: Int, x: Int, y: Int): ByteArray = (tomtom()?.takeIf { canPictures } ?: throw java.io.IOException("No key")).let { k -> use.ask(KeyUse.Service.Pictures) { k.picture(z, x, y) } }

    /** Crashes and closures can be had, with a key or without. */
    val canTrouble: Boolean get() = canTraffic || (allows(Purpose.Traffic) && (london() || highwaysKey().isNotBlank()))

    /** Online search (call off the main thread); empty when no key or no signal. */
    fun search(q: String, lat: Double?, lon: Double?): List<OnlinePlace> = if (!canSearch) emptyList() else
        runCatching { tomtom()?.let { t -> use.ask(KeyUse.Service.Search) { t.search(q, lat, lon) } } ?: here()?.search(q, lat, lon) }.getOrNull().orEmpty()

    fun nearby(kind: NearbyKind, lat: Double, lon: Double): List<OnlinePlace> = if (!canSearch || !kind.online) emptyList() else
        runCatching { tomtom()?.let { t -> use.ask(KeyUse.Service.Search) { t.nearby(kind, lat, lon) } } ?: here()?.nearby(kind, lat, lon) }.getOrNull().orEmpty()

    fun chargingNow(id: String): ChargingNow? = if (!canChargers) null else runCatching { tomtom()?.let { t -> use.ask(KeyUse.Service.Chargers) { t.chargingNow(id) } } }.getOrNull()

    /** Traffic on the roads in one tile. Throws when it cannot be had, so the caller can wait before asking again. */
    fun roadTraffic(t: TrafficLayer.TileId): ByteArray = (tomtom()?.takeIf { canTraffic } ?: throw java.io.IOException("No key")).let { k -> use.ask(KeyUse.Service.Tiles) { k.roadTraffic(t) } }

    /** What is wrong on the roads in a box (at most 10,000 square km), or null when it cannot be had. */
    fun incidents(south: Double, west: Double, north: Double, east: Double): List<OnlineIncident>? = if (!canTrouble) null else
        listOf(
            if (tomtom() != null) runCatching { tomtom()?.let { t -> use.ask(KeyUse.Service.Incidents) { t.incidents(south, west, north, east) } } }.getOrNull()
            else if (london()) tfl.incidents(TrafficLayer.Box(south, west, north, east)) else null, // never both: one thing would be told twice
            // With TomTom's news only what is shut: that is National Highways' own to say. The engine tells one thing once.
            england()?.incidents(TrafficLayer.Box(south, west, north, east))?.filter { tomtom() == null || it.category == NationalHighways.CLOSED },
        ).filterNotNull().takeIf { it.isNotEmpty() }?.flatten()

    private var england: Pair<String, NationalHighways>? = null

    /** Kept while the key is the same: it remembers what it has asked. */
    @Synchronized
    private fun england(): NationalHighways? {
        val k = highwaysKey().trim()
        if (k.isEmpty()) return null.also { england = null }
        return (england?.takeIf { it.first == k } ?: (k to highways(k)).also { england = it }).second
    }

    /** Marks TomTom's lanes and ours at real junctions. [say]: how far it has got. */
    suspend fun compareLanes(junctions: String, say: (String) -> Unit): String = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
        val t = tomtom() ?: throw java.io.IOException("no TomTom key")
        val c = LaneCompare(junctions)
        use.forgetRefusals(KeyUse.Service.Facts)
        c.run({ path ->
            kotlinx.coroutines.delay(250) // a few a second is all a free key allows
            use.ask(KeyUse.Service.Facts) { t.roadFacts(path, listOf("lanes")) }
        }) { k -> say("$k of ${c.junctions.size}") }
    }

    /** What a key turned out not to give, and when to try again: a refusal can also mean the free requests are used up. */
    private val lacks = java.util.concurrent.ConcurrentHashMap<String, Long>()
    private fun lacking(what: String) = (lacks[what] ?: 0L) > System.currentTimeMillis()

    /**
     * Speed limits and lanes along our route; null when there is no answer (ask again later). Empty when this
     * key does not give them.
     */
    /** Tolls, unpaved roads and road numbers along our route, only to hold against our map; null when there is no answer. */
    fun roadsToCompare(latLon: DoubleArray): RoadFacts? {
        val key = tomtomKey().trim()
        val t = tomtom()?.takeIf { canTraffic } ?: return null
        // The numbers are the part that a key may not give: then the rest without them.
        for (want in listOf(listOf("toll", "unpaved", "roadShields"), listOf("toll", "unpaved"))) {
            if (lacking("$key ${want.last()}")) continue
            try {
                return use.ask(KeyUse.Service.Facts) { t.roadFacts(latLon, want) }
            } catch (e: Http.Refused) {
                if (e.code != 400 && e.code != 403) return null
                lacks["$key ${want.last()}"] = System.currentTimeMillis() + LACKS_MS
                use.forgetRefusals(KeyUse.Service.Facts)
            } catch (_: Exception) {
                return null
            }
        }
        return null
    }

    fun roadFacts(latLon: DoubleArray): RoadFacts? {
        val key = tomtomKey().trim()
        val t = tomtom()?.takeIf { canTraffic } ?: return null
        val want = listOf("speedLimit", "lanes").filter { !lacking("$key $it") }
        if (want.isEmpty()) return RoadFacts(DoubleArray(0), emptyList(), emptyList())
        return try {
            use.ask(KeyUse.Service.Facts) { t.roadFacts(latLon, want) }
        } catch (e: Http.Refused) {
            if (e.code != 400 && e.code != 403) return null
            // One of the two is not for this key: find out which, and use the other.
            val got = want.mapNotNull { w ->
                try {
                    use.forgetRefusals(KeyUse.Service.Facts)
                    use.ask(KeyUse.Service.Facts) { t.roadFacts(latLon, listOf(w)) }
                } catch (r: Http.Refused) {
                    if (r.code == 400 || r.code == 403) lacks["$key $w"] = System.currentTimeMillis() + LACKS_MS
                    null
                } catch (_: Exception) {
                    null
                }
            }
            // The one it does give can be asked for again at once.
            if (got.isNotEmpty()) use.forgetRefusals(KeyUse.Service.Facts)
            // Never two answers here: then both would have come together.
            got.firstOrNull() ?: if (want.all { lacking("$key $it") }) RoadFacts(DoubleArray(0), emptyList(), emptyList()) else null
        } catch (_: Exception) {
            null
        }
    }

    /** Traffic along our route, or null (no TomTom key, no signal, or TomTom could not follow the route). */
    fun traffic(latLon: DoubleArray): TrafficResult? = if (!canTraffic) null else runCatching { tomtom()?.let { t -> use.ask(KeyUse.Service.Route) { t.traffic(latLon) } } }.getOrNull()

    private companion object {
        const val LACKS_MS = 60 * 60_000L
    }
}
