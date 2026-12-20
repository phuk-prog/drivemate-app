package com.drivemate.app.online

import org.json.JSONArray

/** HERE's online search and nearby places with the driver's own key (an alternative to TomTom). */
class Here(private val key: String) {
    fun test(): String {
        discover("London", 51.5, -0.12, 1)
        return "HERE key works"
    }

    fun search(query: String, lat: Double?, lon: Double?, limit: Int = 10): List<OnlinePlace> =
        discover(query, lat ?: 54.0, lon ?: -2.5, limit)

    fun nearby(kind: NearbyKind, lat: Double, lon: Double, radiusM: Int = 8000, limit: Int = 20): List<OnlinePlace> {
        val j = Http.get(
            "https://browse.search.hereapi.com/v1/browse?at=$lat,$lon&in=circle:$lat,$lon;r=$radiusM" +
                "&categories=${kind.hereCategories}&limit=$limit&apiKey=$key",
        )
        return items(j.optJSONArray("items")).sortedBy { it.distanceM }
    }

    private fun discover(q: String, lat: Double, lon: Double, limit: Int): List<OnlinePlace> {
        val j = Http.get(
            "https://discover.search.hereapi.com/v1/discover?at=$lat,$lon&in=countryCode:GBR&limit=$limit&q=${Http.enc(q)}&apiKey=$key",
        )
        return items(j.optJSONArray("items"))
    }

    private fun items(a: JSONArray?): List<OnlinePlace> {
        if (a == null) return emptyList()
        return (0 until a.length()).map { a.getJSONObject(it) }.mapNotNull { r ->
            val pos = r.optJSONObject("position") ?: return@mapNotNull null
            val addr = r.optJSONObject("address")
            val name = r.optString("title")
            val area = listOfNotNull(addr?.optString("district"), addr?.optString("city"), addr?.optString("postalCode"))
                .filter { it.isNotEmpty() && it != name }.distinct().joinToString(", ")
            OnlinePlace(name, area, pos.getDouble("lat"), pos.getDouble("lng"), r.optDouble("distance", -1.0), source = "HERE")
        }
    }
}
