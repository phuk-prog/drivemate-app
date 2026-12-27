package com.drivemate.app.online

import java.io.IOException
import org.json.JSONObject

/**
 * Looks after the driver's own key: counts what it has been asked for this month, waits after a refusal or
 * with no signal (longer each time) instead of asking again and again, and asks for less when most of
 * TomTom's free monthly requests are used. It never stops asking altogether: the driver may have a bigger plan.
 */
class KeyUse(
    private val now: () -> Long = System::currentTimeMillis,
    private val load: () -> String? = { null },
    private val save: (String) -> Unit = {},
) {
    /** TomTom's free requests a month (docs.tomtom.com/pricing, 23 Dec 2026). */
    enum class Service(val label: String, val free: Int) {
        Route("route checks", 20_000), Facts("limits and lanes", 20_000), Incidents("traffic reports", 2_500),
        Search("searches", 2_500), Tiles("map traffic", 200_000), Chargers("charger checks", 2_500), Pictures("satellite pictures", 50_000),
    }

    /** Not asked: the last answers say to wait. */
    class Waiting(val untilMs: Long) : IOException("Waiting before asking again")

    private class Gate { var until = 0L; var fails = 0 }

    private val gates = Service.entries.associateWith { Gate() }
    private var month = ""
    private val counts = IntArray(Service.entries.size)

    init {
        runCatching {
            val j = JSONObject(load() ?: "{}")
            month = j.optString("month")
            for (s in Service.entries) counts[s.ordinal] = j.optInt(s.name)
        }
    }

    /** Asks, unless it is time to wait: then throws [Waiting]. */
    fun <T> ask(s: Service, f: () -> T): T {
        val g = gates.getValue(s)
        synchronized(this) {
            if (now() < g.until) throw Waiting(g.until)
            count(s)
        }
        try {
            return f().also { synchronized(this) { g.fails = 0; g.until = 0 } }
        } catch (e: IOException) {
            synchronized(this) {
                val (first, most) = when ((e as? Http.Refused)?.code) {
                    400, 404 -> 0L to 0L // about this one request, not the key or the service
                    401, 403 -> 10 * MINUTE to 60 * MINUTE // no such permission, or the free requests are used up
                    429 -> MINUTE to 15 * MINUTE
                    else -> 15_000L to 3 * MINUTE // no signal, or the service is in trouble
                }
                g.until = now() + minOf(most, first shl minOf(g.fails, 8))
                if (first > 0) ++g.fails
            }
            throw e
        }
    }

    /** The driver changed the key, or pressed Test: what was refused before may work now. */
    @Synchronized
    fun forgetRefusals(s: Service? = null) = gates.forEach { (k, g) -> if (s == null || s == k) { g.until = 0; g.fails = 0 } }

    /** How much longer than usual to wait between routine checks: 1, 2 or 4. */
    @Synchronized
    fun stretch(s: Service): Int {
        val used = used(s).toDouble() / s.free
        return if (used >= 0.95) 4 else if (used >= 0.75) 2 else 1
    }

    @Synchronized
    fun used(s: Service): Int {
        newMonth()
        return counts[s.ordinal]
    }

    /** "1,204 route checks, 310 traffic reports", or "" for nothing yet this month. */
    fun summary(): String = Service.entries.filter { used(it) > 0 }
        .joinToString(", ") { "%,d %s".format(java.util.Locale.UK, used(it), it.label) }

    private fun count(s: Service) {
        newMonth()
        counts[s.ordinal]++
        val j = JSONObject().put("month", month)
        for (x in Service.entries) j.put(x.name, counts[x.ordinal])
        save(j.toString())
    }

    private fun newMonth() {
        val m = java.time.Instant.ofEpochMilli(now()).atZone(java.time.ZoneOffset.UTC).let { "%d-%02d".format(java.util.Locale.ROOT, it.year, it.monthValue) }
        if (m == month) return
        month = m
        counts.fill(0)
    }

    private companion object { const val MINUTE = 60_000L }
}
