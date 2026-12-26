package com.drivemate.app.engine

/** Kotlin face of the C++ engine. Everything here runs on-device, offline. */
object Engine {
    init {
        System.loadLibrary("drivemate_jni")
    }

    data class DisplayDistance(val value: String, val unit: String)

    val version: String get() = nativeVersion()

    /** A distance as every screen shows it: "150" yds, "0.4" mi, "6.2" mi; or metres and kilometres. */
    fun displayDistance(metres: Double): DisplayDistance {
        val parts = nativeDisplayDistance(metres)
        return DisplayDistance(parts[0], parts[1])
    }

    /** As the voice says it: "half a mile", "300 yards", or in metres and kilometres when the driver chose those. */
    fun spokenDistance(metres: Double): String = nativeSpokenDistance(metres)

    /** Kilometres and metres instead of miles and yards, everywhere at once: the screen, the voice and the car. Speeds stay in mph. */
    var kilometres = false
        set(on) { field = on; nativeSetKilometres(on) }

    fun distanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double =
        nativeDistanceM(lat1, lon1, lat2, lon2)

    /** Sunrise and sunset (Unix ms) for the UTC day of [ms]; null rise/set when the sun stays up or down. */
    data class Sun(val alwaysUp: Boolean, val alwaysDown: Boolean, val riseMs: Long, val setMs: Long) {
        fun isDay(ms: Long) = alwaysUp || (!alwaysDown && ms >= riseMs && ms < setMs)
    }

    fun sunTimes(lat: Double, lon: Double, ms: Long): Sun {
        val v = nativeSunTimes(lat, lon, ms)
        return Sun(v[0] == 1L, v[0] == 2L, v[1], v[2])
    }

    /** The road at a point (name, else number), "" if none. [headingDeg]: NaN when parked. */
    fun roadAt(core: RoutingCore, ways: WayDetails, lat: Double, lon: Double, headingDeg: Double): String =
        String(nativeRoadAt(core.nativeHandle, ways.nativeHandle, lat, lon, headingDeg), Charsets.UTF_8)

    /** Used by [RoutingCore.open]: maps the core file and returns its native handle. */
    @Throws(java.io.IOException::class)
    internal fun openRoutingCore(path: String): Long = nativeOpenRoutingCore(path)

    /** The usual traffic delay at this time against the all-day average; [weekday] 0 Monday to 6 Sunday, [hour] 0 to 24. */
    fun typicalBusyness(weekday: Int, hour: Double): Double = nativeTypicalBusyness(weekday, hour)

    /** The driver's pace from their last drives, each the real time over ours. */
    fun learnedPace(ratios: List<Double>): Double = nativeLearnedPace(ratios.toDoubleArray())

    /**
     * Builds the new map file [to] from [old] and a small update. False when [stop] said to stop. Throws IOException
     * when the update is damaged or for another file. Takes seconds to minutes: call off the main thread.
     */
    @Throws(java.io.IOException::class)
    fun applyDelta(old: String, delta: String, to: String, progress: DeltaProgress): Boolean = nativeApplyDelta(old, delta, to, progress)

    fun interface DeltaProgress {
        /** Gets 0 to 1 now and then; return false to stop. */
        fun at(done: Double): Boolean
    }

    private external fun nativeApplyDelta(old: String, delta: String, to: String, progress: DeltaProgress): Boolean
    private external fun nativeTypicalBusyness(weekday: Int, hour: Double): Double
    private external fun nativeLearnedPace(ratios: DoubleArray): Double
    private external fun nativeVersion(): String
    private external fun nativeRoadAt(core: Long, ways: Long, lat: Double, lon: Double, heading: Double): ByteArray
    private external fun nativeSunTimes(lat: Double, lon: Double, ms: Long): LongArray
    private external fun nativeOpenRoutingCore(path: String): Long

    /** Used by [WayDetails.open]: maps the road details file and returns its native handle. */
    @Throws(java.io.IOException::class)
    internal fun openWays(path: String): Long = nativeOpenWays(path)
    internal fun closeWays(handle: Long) = nativeCloseWays(handle)
    private external fun nativeOpenWays(path: String): Long
    private external fun nativeCloseWays(handle: Long)
    private external fun nativeSpokenDistance(metres: Double): String
    private external fun nativeSetKilometres(on: Boolean)
    private external fun nativeDisplayDistance(metres: Double): Array<String>
    private external fun nativeDistanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double
}
