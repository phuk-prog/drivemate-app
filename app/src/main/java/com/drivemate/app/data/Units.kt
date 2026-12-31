package com.drivemate.app.data

/** The numbers that everything is measured with, once each. The engine has the same in dm/units.hpp. */
const val METRES_PER_MILE = 1609.344
const val MPS_PER_MPH = 0.44704
const val MPH_PER_MPS = 2.236936

/** Distances to choose from, by name. */
val SOME_DISTANCES = listOf("550 yards" to 503.0, "Half a mile" to 805.0, "1 mile" to 1609.0)
