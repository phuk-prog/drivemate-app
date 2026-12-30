package com.drivemate.app.data

import org.json.JSONObject
import kotlin.math.floor
import kotlin.math.roundToInt

/** What is driven: which limits, bans, charges and legal speeds hold. [code]: the engine's number for the class. */
enum class VehicleKind(val label: String, val code: Int, val heightM: Double, val widthM: Double, val lengthM: Double, val weightT: Double) {
    Car("Car", 1, 0.0, 0.0, 0.0, 0.0),
    Electric("Electric car", 1, 0.0, 0.0, 0.0, 0.0),
    Taxi("Taxi", 1, 0.0, 0.0, 0.0, 0.0),
    Motorbike("Motorbike", 2, 0.0, 0.0, 0.0, 0.0),
    Van("Van", 4, 2.6, 2.1, 6.0, 3.5),
    Caravan("Car and caravan", 8, 2.7, 2.35, 12.0, 3.5),
    Lorry("Lorry", 16, 4.5, 2.55, 16.5, 44.0);

    /** Cars and motorbikes fit wherever they are let in; the others are asked for their size. */
    val sized: Boolean get() = heightM > 0
}

/** The driver's own vehicle, kept on this phone. */
data class Vehicle(
    val kind: VehicleKind = VehicleKind.Car,
    val heightM: Double = kind.heightM, val widthM: Double = kind.widthM, val lengthM: Double = kind.lengthM, val weightT: Double = kind.weightT,
    /** Meets the standard of the clean air zones, so it pays nothing there. */
    val clean: Boolean = true,
    /** Rather a longer way than pay to drive in a zone. */
    val avoidZones: Boolean = false,
    /** The most on one axle, in tonnes; 0: not given, and worked out from the weight. */
    val axleT: Double = 0.0,
    val fuel: Fuel = Fuel.Petrol,
    /** Miles to the gallon, as the driver finds it; 0: not given, and no journey is priced. */
    val mpg: Int = 0,
) {
    enum class Fuel(val label: String) { Petrol("Petrol"), Diesel("Diesel"), Hybrid("Hybrid") }

    val isClean: Boolean get() = clean || kind == VehicleKind.Electric

    fun toJson(): JSONObject = JSONObject().put("kind", kind.name).put("h", heightM).put("w", widthM).put("l", lengthM).put("t", weightT).put("clean", clean).put("avoid", avoidZones).put("axle", axleT).put("fuel", fuel.name).put("mpg", mpg)

    companion object {
        fun fromJson(o: JSONObject): Vehicle {
            val k = VehicleKind.valueOf(o.getString("kind"))
            return Vehicle(k, o.optDouble("h", k.heightM), o.optDouble("w", k.widthM), o.optDouble("l", k.lengthM), o.optDouble("t", k.weightT), o.optBoolean("clean", true), o.optBoolean("avoid"), o.optDouble("axle", 0.0),
                runCatching { Fuel.valueOf(o.getString("fuel")) }.getOrDefault(Fuel.Petrol), o.optInt("mpg"))
        }

        /** As on British signs, both ways: 4.5 m (14'9"). The inches are rounded down, as on a sign. */
        fun metresText(m: Double): String {
            val inches = floor(m / 0.0254 + 1e-6).toInt()
            return "${"%.2f".format(m).trimEnd('0').trimEnd('.')} m (${inches / 12}'${inches % 12}\")"
        }
        fun tonnesText(t: Double): String = "${if (t == t.roundToInt().toDouble()) t.roundToInt().toString() else "%.1f".format(t)} t"
    }
}

/** What a way costs in a zone or at a toll. */
data class RouteCharge(val name: String, val lowPence: Int, val highPence: Int, val banned: Boolean, val note: String, /** How far along the route it begins. */ val atM: Double = 0.0) {
    val text: String get() = when {
        banned -> "$name: your vehicle is not allowed in"
        highPence < 0 -> "$name: there is a charge"
        lowPence == highPence -> "$name ${pounds(highPence)}"
        else -> "$name ${pounds(lowPence)} to ${pounds(highPence)}"
    }

    companion object {
        fun pounds(pence: Int): String = if (pence % 100 == 0) "£${pence / 100}" else "£%d.%02d".format(pence / 100, pence % 100)
    }
}

/** A limit on the way that this vehicle is over. [endsThere]: fine for a journey that ends there. */
data class RouteLimit(val kind: Char, val value: Double, val endsThere: Boolean, val atM: Double) {
    val text: String get() = when (kind) {
        'H' -> "Height limit ${Vehicle.metresText(value)}"
        'W' -> "Width limit ${Vehicle.metresText(value)}"
        'L' -> "Length limit ${Vehicle.metresText(value)}"
        'T' -> "Weight limit ${Vehicle.tonnesText(value)}"
        'A' -> "Axle weight limit ${Vehicle.tonnesText(value)}"
        else -> "Not open to your vehicle"
    } + if (endsThere) ", except for access" else ""
}
