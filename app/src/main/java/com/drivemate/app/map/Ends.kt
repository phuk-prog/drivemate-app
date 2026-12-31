package com.drivemate.app.map

import com.drivemate.app.engine.Engine

/**
 * What lies before and after a route. The car can stand in a yard or a car park that the map has no road in, and the place itself is seldom on the
 * road: there a line of dots shows which way it is. It is straight, and no road.
 */
class Ends(/** Ways into the car parks at the end: lat, lon, ... */ val gates: DoubleArray, /** Lines: lat, lon, ..., two NaN between one and the next. */ val leads: DoubleArray,
    /** From the car to where the route begins; 0: it stands on it. */ val startM: Double, val startDeg: Double, /** From where it ends to the place. */ val endM: Double,
    /** The place itself, where the pin stands; NaN: at the end of the route. */ val lat: Double = Double.NaN, val lon: Double = Double.NaN) {
    companion object {
        val NONE = Ends(DoubleArray(0), DoubleArray(0), 0.0, 0.0, 0.0)
        /** Nearer than this the car is as good as on the road: a GPS place is no better. */
        private const val WORTH_M = 15.0
        private const val MOST_M = 1_500.0

        /** [from], [to]: lat, lon of the car and of the place itself. */
        fun of(route: DoubleArray, from: DoubleArray, to: DoubleArray, gates: DoubleArray): Ends {
            if (route.size < 4 || from.size < 2) return NONE
            val n = route.size
            val startM = Engine.distanceM(from[0], from[1], route[0], route[1])
            val endM = Engine.distanceM(route[n - 2], route[n - 1], to[0], to[1])
            val leads = ArrayList<Double>()
            if (startM in WORTH_M..MOST_M) leads += listOf(from[0], from[1], route[0], route[1])
            if (endM in WORTH_M..MOST_M) {
                if (leads.isNotEmpty()) leads += listOf(Double.NaN, Double.NaN)
                leads += listOf(route[n - 2], route[n - 1], to[0], to[1])
            }
            val deg = Math.toDegrees(Math.atan2((route[1] - from[1]) * Math.cos(Math.toRadians(from[0])), route[0] - from[0]))
            return Ends(gates, leads.toDoubleArray(), if (startM in WORTH_M..MOST_M) startM else 0.0, (deg + 360) % 360, if (endM in WORTH_M..MOST_M) endM else 0.0,
                if (endM in WORTH_M..MOST_M) to[0] else Double.NaN, if (endM in WORTH_M..MOST_M) to[1] else Double.NaN)
        }
    }
}
