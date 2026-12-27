package com.drivemate.app.data

/** What a way is chosen for. The order is the engine's; [bit]: how it goes along with what is to be avoided. */
enum class RouteGoal(val label: String, val bit: Int) { Quickest("The quickest", 0), Shortest("The shortest", 16), LeastFuel("The least fuel", 32), Scenic("The most scenic", 256) }

/** Of the numbers that say what routes keep off, only those: for what is about time alone. */
const val AVOID_ONLY = 15
/** Of the ways found, the ones with easier junctions come first. */
const val EASY_BIT = 128
/** The car is electric: it gets some of a hill back on the way down. */
const val ELECTRIC_BIT = 64
