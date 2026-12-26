package com.drivemate.app.online

import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI
import java.net.URL
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit

/**
 * Closed roads and lanes on England's motorways and big A roads, from National Highways' Road and Lane Closures service (DATEX II, version
 * 2.0), with the driver's own free key. "Powered by National Highways' Transport Data Feeds". The list is for all of England, so where the
 * driver goes is not sent. The key goes in a header, never in an address.
 *
 * A road is shut for our routes only when National Highways says that the whole carriageway is closed and that it is so now ("active").
 * Works that should have begun but are not confirmed are a warning. Its lines are drawn the way the traffic goes.
 */
class NationalHighways(
    private val key: String, private val now: () -> Long = System::currentTimeMillis,
    private val get: (address: String, key: String) -> Page = ::fetch,
) {
    /** One page of the list, and the address of the next, or null. */
    class Page(val body: String, val next: String?)

    private class Part(val every: Long, val type: String) {
        var kept: List<OnlineIncident>? = null
        var askedAt = 0L
        var gotAt = 0L
    }

    private val unplanned = Part(5 * 60_000L, "unplanned")
    private val planned = Part(30 * 60_000L, "planned")
    private var quietUntil = 0L
    /** What the last try came to, "" when it went well. */
    var trouble = ""
        private set

    /** What is closed in the box, or null when it cannot be had. */
    @Synchronized
    fun incidents(b: TrafficLayer.Box): List<OnlineIncident>? {
        if (b.north < SOUTH || b.south > NORTH || b.east < WEST || b.west > EAST) return emptyList()
        for (p in listOf(unplanned, planned)) refresh(p)
        val all = listOf(unplanned, planned).mapNotNull { it.kept }
        if (all.isEmpty()) return null
        return all.flatten().filter { i -> (0 until i.points.size / 2).any { i.points[2 * it] in b.south..b.north && i.points[2 * it + 1] in b.west..b.east } }
    }

    private fun refresh(p: Part) {
        val t = now()
        if (t >= quietUntil && (p.askedAt == 0L || t - p.askedAt > p.every || t < p.askedAt)) {
            p.askedAt = t
            try {
                p.kept = all(p.type, t)
                p.gotAt = t
                trouble = ""
            } catch (e: Http.Refused) {
                trouble = e.message.orEmpty()
                // Ten questions a minute is the limit; a key that is refused will not be liked better in a minute.
                quietUntil = t + if (e.code == 401 || e.code == 403) 30 * 60_000L else 2 * 60_000L
            } catch (e: IOException) {
                trouble = e.message.orEmpty()
            } catch (e: org.json.JSONException) {
                trouble = "The answer could not be read"
            }
        }
        if (t - p.gotAt > OLD_MS) p.kept = null
    }

    private fun all(type: String, t: Long): List<OnlineIncident> {
        val time = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss").withZone(ZoneOffset.UTC) // no zone in it: a Z is refused
        val from = Instant.ofEpochMilli(t).minus(if (type == "planned") 12 else 24, ChronoUnit.HOURS)
        var at: String? = "$URL?closureType=$type&startDateTime=${time.format(from)}&endDateTime=${time.format(Instant.ofEpochMilli(t).plus(2, ChronoUnit.HOURS))}"
        val out = ArrayList<OnlineIncident>()
        var pages = 0
        while (at != null && pages < MOST_PAGES) {
            val p = get(at, key)
            out += read(p.body, type == "planned", t)
            pages++
            at = p.next?.takeIf { it != at && it.isNotBlank() }?.let(::follow)
        }
        return out
    }

    /** For Settings: whether the key is good, and what there is to know now. Throws what went wrong. */
    fun test(): String {
        val l = try {
            all("unplanned", now())
        } catch (e: org.json.JSONException) {
            throw IOException("National Highways answered in a way the app cannot read")
        }
        val shut = l.count { it.category == CLOSED }
        return "Works. Closed now without warning: $shut stretch${if (shut == 1) "" else "es"} of road, and lanes shut on ${l.size - shut} more."
    }

    companion object {
        const val HOST = "api.data.nationalhighways.co.uk"
        const val URL = "https://$HOST/roads/v2.0/closures"
        private const val MOST_PAGES = 4
        private const val OLD_MS = 60 * 60_000L
        private const val STALE_MS = 12 * 60 * 60_000L
        private const val SOUTH = 49.8; private const val NORTH = 55.9; private const val WEST = -6.5; private const val EAST = 1.9
        // The live traffic's numbers, as TomTom gives them.
        const val CLOSED = 8
        const val LANE_CLOSED = 7
        const val ROADWORKS = 9

        /** The next page: an address of the same service or only its cursor. Anything else is not followed, so the key goes nowhere else. */
        internal fun follow(next: String): String? = runCatching {
            if (next.startsWith("http")) next.takeIf { URI(it).let { u -> u.scheme == "https" && u.host == HOST && u.port == -1 && u.userInfo == null } }
            else "$URL?pageCursor=${Http.enc(next)}"
        }.getOrNull()

        /** One page of the list as ours. Throws when it is no such list; an entry that cannot be read is left out. */
        fun read(json: String, planned: Boolean, nowMs: Long): List<OnlineIncident> {
            val root = JSONObject(json)
            val payload = root.optJSONObject("D2Payload") ?: root.optJSONObject("d2Payload") ?: throw org.json.JSONException("no D2Payload")
            val out = ArrayList<OnlineIncident>()
            val seen = HashSet<String>()
            val situations = payload.optJSONArray("situation") ?: return out
            for (i in 0 until situations.length()) {
                val records = situations.optJSONObject(i)?.optJSONArray("situationRecord") ?: continue
                for (k in 0 until records.length()) runCatching {
                    val r = records.getJSONObject(k)
                    one(r.optJSONObject("sitRoadOrCarriagewayOrLaneManagement") ?: r, planned, nowMs, seen, out)
                }
            }
            return out
        }

        private fun one(r: JSONObject, planned: Boolean, nowMs: Long, seen: MutableSet<String>, out: MutableList<OnlineIncident>) {
            val validity = r.getJSONObject("validity")
            val status = validity.optString("validityStatus")
            if (status != "active" && !(planned && status == "planned")) return // suspended: it is over
            val times = validity.optJSONObject("validityTimeSpecification") ?: JSONObject()
            fun time(o: JSONObject, name: String) = o.optString(name).takeIf { it.length > 10 }?.let { Instant.parse(it).toEpochMilli() }
            if ((time(times, "overallStartTime") ?: 0L) > nowMs) return
            if (planned) {
                if ((time(times, "overallEndTime") ?: Long.MAX_VALUE) < nowMs) return // stays "active" for a week afterwards
            } else {
                // Its end is always given as a quarter of an hour after its start, while it goes on: no use. When it was last heard of is.
                val heard = time(r, "situationRecordVersionTime") ?: time(times, "overallStartTime") ?: return
                if (nowMs - heard > STALE_MS) return
            }
            val type = r.optJSONObject("roadOrCarriagewayOrLaneManagementType")?.optString("value") ?: r.optString("roadOrCarriagewayOrLaneManagementType")
            // The number of "operational" lanes is how many the road has, also when all are shut: the type says whether it is open.
            val whole = type == "carriagewayClosures" || type == "roadClosed"
            val what = when {
                whole && status == "active" -> CLOSED
                whole -> ROADWORKS
                type == "laneClosures" || type == "narrowLanes" -> LANE_CLOSED
                else -> return
            }
            places(r.opt("locationReference")) { line, bound ->
                if (!seen.add("$what ${line.joinToString(",")}")) return@places
                val way = Compass.of(bound)
                // Drawn against the way it is said to go: something is not as we know it, so no road is shut.
                val sure = way == null || Compass.apart(line, way) < 120
                out += OnlineIncident(line, if (what == CLOSED && !sure) LANE_CLOSED else what, 0.0)
            }
        }

        /** Every line in the location, however deep, with the direction said beside it ("southBound", or ""). */
        private fun places(o: Any?, bound: String = "", found: (DoubleArray, String) -> Unit) {
            when (o) {
                is JSONArray -> for (i in 0 until o.length()) places(o.opt(i), bound, found)
                is JSONObject -> {
                    val here = o.optJSONObject("locSingleRoadLinearLocation")?.optJSONArray("linearWithinLinearElement")?.optJSONObject(0)?.optString("directionOnLinearSection").orEmpty().ifEmpty { bound }
                    val list = o.opt("posList")
                    if (list is String) {
                        val v = list.trim().split(Regex("\\s+")).mapNotNull { it.toDoubleOrNull() }
                        // Latitude first; and in this country.
                        if (v.size >= 4 && v.size % 2 == 0 && v.indices.all { if (it % 2 == 0) v[it] in 49.0..61.0 else v[it] in -9.0..3.0 }) found(v.toDoubleArray(), here)
                    }
                    for (k in o.keys()) if (k != "posList") places(o.opt(k), here, found)
                }
            }
        }

        private fun fetch(address: String, key: String): Page {
            val c = URL(address).openConnection() as HttpURLConnection
            c.connectTimeout = 10_000
            c.readTimeout = 25_000
            c.instanceFollowRedirects = false // the key is for this service only
            c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
            c.setRequestProperty("Ocp-Apim-Subscription-Key", key)
            c.setRequestProperty("X-Response-MediaType", "application/json")
            try {
                when (val code = c.responseCode) {
                    200 -> Unit
                    401, 403 -> throw Http.Refused(code, "National Highways did not accept the key. Is it for \"Road and Lane Closures\"?")
                    429 -> throw Http.Refused(code, "Too many requests for this key just now. Try again in a minute.")
                    else -> throw Http.Refused(code, "National Highways answered $code")
                }
                val out = ByteArrayOutputStream()
                c.inputStream.use { s ->
                    val b = ByteArray(1 shl 16)
                    while (true) {
                        val n = s.read(b)
                        if (n < 0) break
                        out.write(b, 0, n)
                        if (out.size() > 24_000_000) throw IOException("The answer was too long")
                    }
                }
                return Page(String(out.toByteArray(), Charsets.UTF_8), c.getHeaderField("x-next"))
            } catch (e: Http.Refused) {
                throw e
            } catch (e: IOException) {
                throw IOException("No answer: check the signal", e)
            } finally {
                c.disconnect()
            }
        }
    }
}

/** "Southbound" and the like, against the way a line goes. */
internal object Compass {
    private val WAYS = mapOf("north" to 0.0, "northeast" to 45.0, "east" to 90.0, "southeast" to 135.0, "south" to 180.0, "southwest" to 225.0, "west" to 270.0, "northwest" to 315.0)

    /** Degrees for "Southbound", "southBound", "north eastbound"; null for "clockwise", "both directions" and the rest. */
    fun of(words: String): Double? = words.lowercase().replace(Regex("[^a-z]"), "").let { w -> if (w.endsWith("bound")) WAYS[w.removeSuffix("bound")] else null }

    /** How far a line (lat, lon, ...) goes from that way, from end to end: 0 to 180. */
    fun apart(line: DoubleArray, way: Double): Double {
        val n = line.size
        val along = Math.toDegrees(Math.atan2((line[n - 1] - line[1]) * Math.cos(Math.toRadians(line[0])), line[n - 2] - line[0]))
        return Math.abs(Math.IEEEremainder(along - way, 360.0))
    }
}
