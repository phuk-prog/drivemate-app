package com.drivemate.app.online

import com.drivemate.app.engine.Engine

/** The engine's traffic rules: provider pieces onto our route, and how bad a piece is. */
object TrafficLayer {
    init {
        Engine.version // loads the native library
    }

    /** Stretches of our route (metres): from, to, level. */
    fun lay(ourRoute: DoubleArray, t: TrafficResult): DoubleArray = nativeLay(ourRoute, t.points, t.starts, t.ends, t.levels)

    fun level(magnitude: Int, speedKmh: Double, closed: Boolean): Int = nativeLevel(magnitude, speedKmh, closed)

    @JvmStatic private external fun nativeLay(ours: DoubleArray, theirs: DoubleArray, starts: IntArray, ends: IntArray, levels: IntArray): DoubleArray
    @JvmStatic private external fun nativeLevel(magnitude: Int, speedKmh: Double, closed: Boolean): Int
}
