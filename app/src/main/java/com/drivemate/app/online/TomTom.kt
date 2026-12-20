package com.drivemate.app.online

import org.json.JSONArray
import org.json.JSONObject

/** TomTom's online services with the driver's own key: search, nearby places, EV availability, traffic. */
class TomTom(private val key: String) {
    private val base = "https://api.tomtom.com"

    /** A cheap request that only succeeds with a working key. */
    fun test(): String {
        get("$base/search/2/search/${Http.enc("London")}.json?limit=1&countrySet=GB")
        return "TomTom key works"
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
    fun traffic(latLon: DoubleArray): TrafficResult {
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
        val j = Http.post(
            "$base/routing/1/calculateRoute/$from:$to/json?key=$key&traffic=true&sectionType=traffic" +
                "&computeTravelTimeFor=all&routeRepresentation=polyline&travelMode=car",
            JSONObject().put("supportingPoints", pts),
        )
        return parseTraffic(j)
    }

    internal fun parseTraffic(j: JSONObject): TrafficResult {
        val route = j.getJSONArray("routes").getJSONObject(0)
        val sum = route.getJSONObject("summary")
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
        val starts = ArrayList<Int>()
        val ends = ArrayList<Int>()
        val levels = ArrayList<Int>()
        val secs = route.optJSONArray("sections") ?: JSONArray()
        for (i in 0 until secs.length()) {
            val s = secs.getJSONObject(i)
            if (s.optString("sectionType") != "TRAFFIC") continue
            starts += s.getInt("startPointIndex")
            ends += s.getInt("endPointIndex")
            levels += TrafficLayer.level(
                s.optInt("magnitudeOfDelay"), s.optDouble("effectiveSpeedInKmh", -1.0), s.optString("simpleCategory") == "ROAD_CLOSURE",
            )
        }
        val travel = sum.getDouble("travelTimeInSeconds")
        val delay = sum.getDouble("trafficDelayInSeconds")
        require(travel.isFinite() && travel >= 0 && delay.isFinite() && delay >= 0)
        require(points.size >= 4 && points.all { it.isFinite() })
        require(starts.indices.all { starts[it] >= 0 && ends[it] >= starts[it] && ends[it] < points.size / 2 })
        return TrafficResult(
            travelS = travel,
            noTrafficS = sum.optDouble("noTrafficTravelTimeInSeconds", travel),
            delayS = delay,
            points = points.toDoubleArray(), starts = starts.toIntArray(), ends = ends.toIntArray(), levels = levels.toIntArray(),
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
