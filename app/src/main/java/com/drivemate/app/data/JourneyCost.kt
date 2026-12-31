package com.drivemate.app.data

import com.drivemate.app.engine.Planner

/** What a way costs: the fuel by the driver's own miles to the gallon and the price round about, and the zones and tolls on it. An estimate. */
object JourneyCost {
    private const val LITRES_A_GALLON = 4.54609

    /** Pounds of fuel; null while the driver has not said what the vehicle does, or no price is known. */
    fun fuel(metres: Double, mpg: Int, pence: Double?): Double? = if (mpg <= 0 || pence == null) null else metres / METRES_PER_MILE / mpg * LITRES_A_GALLON * pence / 100

    /** "About £8 in fuel, £11.50 with the charges". Charges with no one price are named on their own and left out here. */
    fun words(o: Planner.Option, mpg: Int, pence: Double?): String? {
        val fuel = fuel(o.metres, mpg, pence) ?: return null
        val sure = o.charges.filter { !it.banned && it.highPence >= 0 && it.lowPence == it.highPence }
        val other = o.charges.any { !it.banned && it !in sure }
        return "About ${pounds(fuel)} in fuel" + (if (sure.isEmpty()) "" else ", ${pounds(fuel + sure.sumOf { it.highPence } / 100.0)} with the charges") + if (other) ", and a charge that varies" else ""
    }

    fun pounds(x: Double): String = "£%.2f".format(java.util.Locale.UK, x)
}
