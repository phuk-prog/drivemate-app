package com.drivemate.app.engine

/** Kotlin face of the C++ engine. Everything here runs on-device, offline. */
object Engine {
    init {
        System.loadLibrary("drivemate_jni")
    }

    data class DisplayDistance(val value: String, val unit: String)

    val version: String get() = nativeVersion()

    /** Turn-card distance in UK style: "300" yds, "½" mi, "6.2" mi. */
    fun displayDistance(metres: Double): DisplayDistance {
        val parts = nativeDisplayDistance(metres)
        return DisplayDistance(parts[0], parts[1])
    }

    /** What the voice says after "In": "300 yards", "half a mile". */
    fun spokenDistance(metres: Double): String = nativeSpokenDistance(metres)

    fun distanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double =
        nativeDistanceM(lat1, lon1, lat2, lon2)

    /** Used by [RoutingCore.open]: maps the core file and returns its native handle. */
    @Throws(java.io.IOException::class)
    internal fun openRoutingCore(path: String): Long = nativeOpenRoutingCore(path)

    private external fun nativeVersion(): String
    private external fun nativeOpenRoutingCore(path: String): Long

    /** Used by [WayDetails.open]: maps the road details file and returns its native handle. */
    @Throws(java.io.IOException::class)
    internal fun openWays(path: String): Long = nativeOpenWays(path)
    internal fun closeWays(handle: Long) = nativeCloseWays(handle)
    private external fun nativeOpenWays(path: String): Long
    private external fun nativeCloseWays(handle: Long)
    private external fun nativeDisplayDistance(metres: Double): Array<String>
    private external fun nativeSpokenDistance(metres: Double): String
    private external fun nativeDistanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double
}
