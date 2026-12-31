package com.drivemate.app.data

import org.json.JSONObject

/**
 * How far an electric car can go, as its driver puts it. DriveMate cannot read the car, so every figure here is the driver's own, and what
 * comes of them is an estimate that leans to the safe side: cold weather and speed take more than the driver may think.
 */
data class EvRange(
    /** Miles on a full battery as the driver finds them, not the maker's figure. 0: not set, and then nothing is said about range. */
    val fullMiles: Int = 0,
    val chargePct: Int = 100,
    /** When the charge was put in: it is not known any more after a drive. */
    val chargeAtMs: Long = 0,
    /** Never to be used up. */
    val reservePct: Int = 15,
    val plug: Plug = Plug.Any,
    /** What the battery holds, and what the car takes at a fast charger at the most: for how long a stop is. */
    val batteryKwh: Int = 60, val mostKw: Int = 100,
) {
    enum class Plug(val label: String, /** As a charger's own list of plugs has it, in any of these words. */ val words: List<String>) {
        Any("Any", emptyList()), Ccs("CCS", listOf("ccs", "combo", "type 2 ccs")), Type2("Type 2", listOf("type 2", "type2", "mennekes")), Chademo("CHAdeMO", listOf("chademo"));

        /** Null: the charger does not say what it has. */
        fun fits(kinds: List<String>): Boolean? = if (this == Any) true else if (kinds.isEmpty()) null else kinds.any { k -> words.any { it in k.lowercase() } }
    }

    val set: Boolean get() = fullMiles > 0

    /** Metres that can be driven before the reserve is touched, with [CARE] taken off. */
    fun usableM(): Double = fullMiles * METRES_PER_MILE * ((chargePct - reservePct).coerceAtLeast(0) / 100.0) * (1 - CARE)

    /** What the battery may hold after [metres], in percent; below 0: it would not get there. */
    fun leftPct(metres: Double): Int = if (!set) 0 else Math.floor(chargePct - 100 * metres / (fullMiles * METRES_PER_MILE * (1 - CARE))).toInt()

    /** The charge is a guess by now. */
    fun old(nowMs: Long): Boolean = nowMs - chargeAtMs > 3 * 3_600_000L

    fun toJson(): JSONObject = JSONObject().put("full", fullMiles).put("charge", chargePct).put("at", chargeAtMs).put("reserve", reservePct).put("plug", plug.name).put("kwh", batteryKwh).put("kw", mostKw)

    companion object {
        const val CARE = 0.12

        fun fromJson(o: JSONObject) = EvRange(o.optInt("full").coerceIn(0, 600), o.optInt("charge", 100).coerceIn(0, 100), o.optLong("at"), o.optInt("reserve", 15).coerceIn(5, 50),
            runCatching { Plug.valueOf(o.getString("plug")) }.getOrDefault(Plug.Any), o.optInt("kwh", 60).coerceIn(10, 200), o.optInt("kw", 100).coerceIn(20, 350))
    }
}
