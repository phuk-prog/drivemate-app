package com.drivemate.app.engine

/** Kotlin handle on the engine's GPS filter. Call [close] when the drive ends. */
class GpsFilter : AutoCloseable {
    data class Estimate(
        val lat: Double,
        val lon: Double,
        val speedMps: Double,
        val headingDeg: Double,
        val accuracyM: Double,
        val coasting: Boolean,
        val tSeconds: Double,
        /** The receiver's own direction in the last fix, or NaN. */
        val courseDeg: Double = Double.NaN,
        /** Without GPS: the speed the motion sensors feel and how far off it may be, or NaN. */
        val sensedMps: Double = Double.NaN,
        val sensedSigma: Double = Double.NaN,
    )

    private var handle: Long

    init {
        Engine.version // loads the native library
        handle = nativeCreate()
    }

    /** [speedMps] and [bearingDeg] are NaN when the phone did not report them. */
    fun update(tSeconds: Double, lat: Double, lon: Double, accuracyM: Double, speedMps: Double, bearingDeg: Double): Estimate =
        toEstimate(nativeUpdate(handle, tSeconds, lat, lon, accuracyM, speedMps, bearingDeg))

    fun predict(tSeconds: Double): Estimate = toEstimate(nativePredict(handle, tSeconds))

    /** Readings of the motion sensors, five numbers each: seconds, 0 (accelerometer, m/s2) or 1 (gyroscope, rad/s), x, y, z. */
    fun motion(readings: DoubleArray, count: Int) = nativeMotion(handle, readings, count)

    override fun close() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    private fun toEstimate(v: DoubleArray) = Estimate(v[0], v[1], v[2], v[3], v[4], v[5] != 0.0, v[6], v[7], v[8], v[9])

    private external fun nativeCreate(): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeUpdate(
        handle: Long, t: Double, lat: Double, lon: Double, acc: Double, speed: Double, bearing: Double,
    ): DoubleArray
    private external fun nativeMotion(handle: Long, readings: DoubleArray, count: Int)
    private external fun nativePredict(handle: Long, t: Double): DoubleArray
}
