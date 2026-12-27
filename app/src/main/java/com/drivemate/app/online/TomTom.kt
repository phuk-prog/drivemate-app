package com.drivemate.app.online

import org.json.JSONArray
import org.json.JSONObject

/** TomTom's online services with the driver's own key: search, nearby places, EV availability, traffic. */
class TomTom(private val key: String, private val base: String = "https://api.tomtom.com") {

    /**
     * Tries each thing DriveMate can use the key for, once, and says which work. Speed limits and lanes
     * can need a different kind of key, so they are asked for on a road that has both (M60, Stockport).
     */
    fun test(): String {
        val works = mutableListOf<String>()
        val not = mutableListOf<String>()
        fun tryIt(name: String, f: () -> Boolean) {
            val ok = try {
                f()
            } catch (e: Http.Refused) {
                if (e.code == 429) throw e
                false
            } catch (_: org.json.JSONException) {
                false
            }
            (if (ok) works else not) += name
        }
        tryIt("search") { get("$base/search/2/search/${Http.enc("London")}.json?limit=1&countrySet=GB").has("results") }
        tryIt("traffic on roads") { roadTraffic(TrafficLayer.TileId(13, 4046, 2653)).isNotEmpty() }
        tryIt("crashes and closures") { get(incidentsUrl(53.38, -2.22, 53.44, -2.12)).has("incidents") }
        val sections = mutableSetOf<String>()
        tryIt("route traffic") {
            val a = get("$base/routing/1/calculateRoute/53.4068,-2.1712:53.4192,-2.2643/json?traffic=true&sectionType=traffic&instructionsType=text&language=en-GB")
            a.getJSONArray("routes").length() > 0
        }
        for ((name, type) in listOf("speed limits" to "speedLimit", "lanes" to "lanes")) tryIt(name) {
            val a = get("$base/routing/1/calculateRoute/53.4068,-2.1712:53.4192,-2.2643/json?sectionType=$type&instructionsType=text&language=en-GB")
                .getJSONArray("routes").getJSONObject(0).optJSONArray("sections") ?: JSONArray()
            for (i in 0 until a.length()) sections += a.getJSONObject(i).optString("sectionType")
            sections.any { it.replace("_", "").equals(type, ignoreCase = true) }
        }
        if (works.isEmpty()) throw java.io.IOException("The key was not accepted")
        return "Works for: ${works.joinToString(", ")}." + if (not.isEmpty()) "" else " Not with this key: ${not.joinToString(", ")}."
    }

    /** Speeds on the roads in one tile, against the speed on a clear road. */
    fun roadTraffic(t: TrafficLayer.TileId): ByteArray =
        Http.bytes("$base/traffic/map/4/tile/flow/relative/${t.z}/${t.x}/${t.y}.pbf?key=$key")

    /** The ground from above, one square of the map, as a JPEG. */
    fun picture(z: Int, x: Int, y: Int): ByteArray = Http.bytes("$base/map/1/tile/sat/main/$z/$x/$y.jpg?key=$key")

    private fun incidentsUrl(south: Double, west: Double, north: Double, east: Double): String {
        val fields = Http.enc("{incidents{type,geometry{type,coordinates},properties{iconCategory,delay}}}")
        return "$base/traffic/services/5/incidentDetails?bbox=%.5f,%.5f,%.5f,%.5f&fields=%s&language=en-GB&timeValidityFilter=present"
            .format(java.util.Locale.ROOT, west, south, east, north, fields)
    }

    fun incidents(south: Double, west: Double, north: Double, east: Double): List<OnlineIncident> =
        parseIncidents(get(incidentsUrl(south, west, north, east)))

    internal fun parseIncidents(j: JSONObject): List<OnlineIncident> {
        val a = j.optJSONArray("incidents") ?: return emptyList()
        return (0 until a.length()).mapNotNull { i ->
            val o = a.getJSONObject(i)
            val g = o.optJSONObject("geometry") ?: return@mapNotNull null
            val c = g.optJSONArray("coordinates") ?: return@mapNotNull null
            val p = o.optJSONObject("properties") ?: return@mapNotNull null
            // A point is one [lon, lat]; a line is a list of them.
            val pts = if (g.optString("type") == "Point") listOf(c) else (0 until c.length()).map { c.getJSONArray(it) }
            val v = DoubleArray(pts.size * 2)
            for ((k, q) in pts.withIndex()) {
                v[2 * k] = q.getDouble(1)
                v[2 * k + 1] = q.getDouble(0)
            }
            if (v.isEmpty() || v.any { !it.isFinite() }) null
            else OnlineIncident(v, p.optInt("iconCategory"), p.optDouble("delay", 0.0).takeIf { it.isFinite() } ?: 0.0)
        }
    }

    fun search(query: String, lat: Double?, lon: Double?, limit: Int = 10): List<OnlinePlace> {
        val near = if (lat != null && lon != null) "&lat=$lat&lon=$lon" else ""
        val j = get("$base/search/2/search/${Http.enc(query)}.json?limit=$limit&countrySet=GB&typeahead=true$near")
        return places(j.optJSONArray("results"))
    }

    fun nearby(kind: NearbyKind, lat: Double, lon: Double, radiusM: Int = 8000, limit: Int = 20): List<OnlinePlace> {
        val j = get("$base/search/2/nearbySearch/.json?lat=$lat&lon=$lon&radius=$radiusM&limit=$limit&categorySet=${kind.tomtomCategories}")
        return places(j.optJSONArray("results")).sortedBy { it.distanceM }
    }

    fun chargingNow(id: String): ChargingNow {
        val j = get("$base/search/2/chargingAvailability.json?chargingAvailability=${Http.enc(id)}")
        var free = 0
        var total = 0
        val kinds = mutableListOf<String>()
        val cs = j.optJSONArray("connectors") ?: JSONArray()
        for (i in 0 until cs.length()) {
            val c = cs.getJSONObject(i)
            total += c.optInt("total")
            free += c.optJSONObject("availability")?.optJSONObject("current")?.optInt("available") ?: 0
            kinds += connectorName(c.optString("type"))
        }
        return ChargingNow(free, total, kinds.distinct())
    }

    /**
     * Live traffic along our own route: TomTom rebuilds the route through our points
     * (so it does not pick another way) and reports its slow pieces and the delay.
     */
    fun traffic(latLon: DoubleArray): TrafficResult =
        parseTraffic(alongRoute(latLon, "&traffic=true&sectionType=traffic&computeTravelTimeFor=all"))

    /** Speed limits and lanes along our own route, asked for the same way. [want]: speedLimit, lanes. */
    fun roadFacts(latLon: DoubleArray, want: List<String>): RoadFacts =
        parseRoadFacts(alongRoute(latLon, "&traffic=false" + want.joinToString("") { "&sectionType=$it" } + "&instructionsType=text&language=en-GB"),
            (if ("toll" in want) 1 else 0) or (if ("unpaved" in want) 2 else 0) or (if ("roadShields" in want) 4 else 0))

    private fun alongRoute(latLon: DoubleArray, extra: String): JSONObject {
        val n = latLon.size / 2
        require(n >= 2)
        // About one point every 150 m is plenty to hold TomTom to our route.
        val keep = mutableListOf(0)
        var last = 0
        for (i in 1 until n - 1) if (metres(latLon, last, i) >= 150) { keep += i; last = i }
        keep += n - 1
        val pts = JSONArray()
        for (i in keep) pts.put(JSONObject().put("latitude", latLon[2 * i]).put("longitude", latLon[2 * i + 1]))
        val from = "${latLon[0]},${latLon[1]}"
        val to = "${latLon[2 * n - 2]},${latLon[2 * n - 1]}"
        return Http.post(
            "$base/routing/1/calculateRoute/$from:$to/json?key=$key$extra&routeRepresentation=polyline&travelMode=car",
            JSONObject().put("supportingPoints", pts), timeoutMs = 20_000,
        )
    }

    /** The route's points, as lat, lon, ... */
    private fun points(route: JSONObject): DoubleArray {
        val points = ArrayList<Double>()
        val legs = route.getJSONArray("legs")
        for (l in 0 until legs.length()) {
            val p = legs.getJSONObject(l).getJSONArray("points")
            for (i in 0 until p.length()) {
                val o = p.getJSONObject(i)
                points += o.getDouble("latitude")
                points += o.getDouble("longitude")
            }
        }
        require(points.size >= 4 && points.all { it.isFinite() })
        return points.toDoubleArray()
    }

    internal fun parseRoadFacts(j: JSONObject, asked: Int = 0): RoadFacts {
        val route = j.getJSONArray("routes").getJSONObject(0)
        val points = points(route)
        val limits = mutableListOf<RoadFacts.Piece>()
        val lanes = mutableListOf<RoadFacts.Piece>()
        val roads = mutableListOf<RoadFacts.Piece>()
        val secs = route.optJSONArray("sections") ?: JSONArray()
        for (i in 0 until secs.length()) {
            val s = secs.getJSONObject(i)
            val a = s.getInt("startPointIndex")
            val b = s.getInt("endPointIndex")
            if (a < 0 || b <= a || b >= points.size / 2) continue
            when (s.optString("sectionType")) {
                // TomTom's figures are km/h; UK limits are mph.
                "SPEED_LIMIT" -> TrafficLayer.ukLimit(s.optDouble("maxSpeedLimitInKmh", 0.0)).takeIf { it > 0 }
                    ?.let { limits += RoadFacts.Piece(a, b, mph = it) }
                "TOLL" -> roads += RoadFacts.Piece(a, b, kind = 1)
                "UNPAVED" -> roads += RoadFacts.Piece(a, b, kind = 2)
                "ROAD_SHIELDS" -> s.optJSONArray("roadShieldReferences")?.let { r ->
                    // Of several the first: the number on the signs of the road itself.
                    (0 until r.length()).firstNotNullOfOrNull { r.optJSONObject(it)?.optString("shieldContent")?.takeIf { t -> t.isNotBlank() } }
                        ?.let { roads += RoadFacts.Piece(a, b, kind = 3, text = it.take(12)) }
                }
                "LANES" -> {
                    val l = s.optJSONArray("lanes") ?: continue
                    lanes += RoadFacts.Piece(a, b, lanes = (0 until l.length()).joinToString("|") { k ->
                        val lane = l.getJSONObject(k)
                        val d = lane.optJSONArray("directions") ?: JSONArray()
                        (0 until d.length()).map { TrafficLayer.laneArrow(d.getString(it)) }.filter { it.isNotEmpty() }.distinct().joinToString(";") +
                            // After the star, the arrow to follow.
                            lane.optString("follow").let { f -> if (f.isEmpty()) "" else "*" + TrafficLayer.laneArrow(f) }
                    })
                }
            }
        }
        return RoadFacts(points, limits, lanes, roads, asked)
    }

    internal fun parseTraffic(j: JSONObject): TrafficResult {
        val route = j.getJSONArray("routes").getJSONObject(0)
        val sum = route.getJSONObject("summary")
        val points = points(route)
        val starts = ArrayList<Int>()
        val ends = ArrayList<Int>()
        val levels = ArrayList<Int>()
        val delays = ArrayList<Double>()
        val secs = route.optJSONArray("sections") ?: JSONArray()
        for (i in 0 until secs.length()) {
            val s = secs.getJSONObject(i)
            if (s.optString("sectionType") != "TRAFFIC") continue
            delays += s.optDouble("delayInSeconds", 0.0).let { if (it.isFinite() && it > 0) it else 0.0 }
            starts += s.getInt("startPointIndex")
            ends += s.getInt("endPointIndex")
            levels += TrafficLayer.level(
                s.optInt("magnitudeOfDelay"), s.optDouble("effectiveSpeedInKmh", -1.0), s.optString("simpleCategory") == "ROAD_CLOSURE",
            )
        }
        val travel = sum.getDouble("travelTimeInSeconds")
        // The delay it names can leave out ordinary busy roads; against the same way with no traffic it is all there.
        val clear = sum.optDouble("noTrafficTravelTimeInSeconds", travel)
        val delay = maxOf(sum.getDouble("trafficDelayInSeconds"), if (clear.isFinite()) travel - clear else 0.0)
        require(travel.isFinite() && travel >= 0 && delay.isFinite() && delay >= 0)
        require(starts.indices.all { starts[it] >= 0 && ends[it] >= starts[it] && ends[it] < points.size / 2 })
        return TrafficResult(
            travelS = travel,
            noTrafficS = clear,
            delayS = delay,
            points = points, starts = starts.toIntArray(), ends = ends.toIntArray(), levels = levels.toIntArray(),
            delays = delays.toDoubleArray(),
        )
    }

    private fun get(url: String) = Http.get(url + (if (url.contains('?')) "&" else "?") + "key=$key")

    private fun places(a: JSONArray?): List<OnlinePlace> {
        if (a == null) return emptyList()
        return (0 until a.length()).map { a.getJSONObject(it) }.mapNotNull { r ->
            val pos = r.optJSONObject("position") ?: return@mapNotNull null
            val addr = r.optJSONObject("address") ?: JSONObject()
            val poi = r.optJSONObject("poi")
            val name = poi?.optString("name")?.takeIf { it.isNotEmpty() }
                ?: addr.optString("streetName").takeIf { it.isNotEmpty() }?.let { st ->
                    addr.optString("streetNumber").takeIf { it.isNotEmpty() }?.let { "$it $st" } ?: st
                }
                ?: addr.optString("freeformAddress")
            val area = listOf(addr.optString("municipalitySubdivision"), addr.optString("municipality"), addr.optString("postalCode"))
                .filter { it.isNotEmpty() && it != name }.distinct().joinToString(", ")
            OnlinePlace(
                name = name, area = area, lat = pos.getDouble("lat"), lon = pos.getDouble("lon"),
                distanceM = r.optDouble("dist", -1.0),
                chargingId = r.optJSONObject("dataSources")?.optJSONObject("chargingAvailability")?.optString("id")?.takeIf { it.isNotEmpty() },
                source = "TomTom",
            )
        }
    }

    private fun metres(v: DoubleArray, a: Int, b: Int): Double {
        val dLat = (v[2 * b] - v[2 * a]) * 111_320.0
        val dLon = (v[2 * b + 1] - v[2 * a + 1]) * 111_320.0 * Math.cos(Math.toRadians(v[2 * a]))
        return Math.hypot(dLat, dLon)
    }

    private fun connectorName(t: String) = when {
        t.contains("CCS") -> "CCS"
        t.contains("CHAdeMO", ignoreCase = true) -> "CHAdeMO"
        t.contains("Type2") || t.contains("IEC62196Type2") -> "Type 2"
        t.contains("Tesla") -> "Tesla"
        else -> t
    }
}
