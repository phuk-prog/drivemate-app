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
        val track: Track = Track.Tracked,
        /** Seconds since the phone last gave a fix, and since one was believed. */
        val receivedAgeS: Double = 0.0, val acceptedAgeS: Double = 0.0,
    ) {
        /** Good enough to act on: to remember where the car is, or to say it has arrived somewhere. */
        val sure: Boolean get() = track == Track.Tracked && accuracyM < 35
    }

    /** What the position is worth, in the engine's order (dm::TrackState). */
    enum class Track(/** For the driver; "" when there is nothing to know. */ val words: String) {
        Acquiring("Finding your exact position"), Tracked(""), Estimated("No GPS signal: estimating your position"),
        Held("No GPS signal for a while: your place is a guess"), Recovering("GPS is back: checking your position"),
    }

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

    /**
     * The satellites' raw signals of one moment, [SIGNAL] numbers each: system, satellite, carrier Hz, strength dB-Hz, 1 if used in the fix,
     * reflected (0 not told, 1 yes, 2 no), when it was sent in ns and how far off that may be; NaN for what is not known.
     * Returns what the phone's accuracy is multiplied by from now: over 1 with signs of reflections, 1 when they say nothing.
     */
    fun signals(tSeconds: Double, rows: DoubleArray, count: Int): Double = nativeSignals(handle, tSeconds, rows, count)

    /** Whether the raw signals are worth their power now: 0 no, 1 yes, 2 with full tracking. [batteryPct] -1: not known. */
    fun tracking(tSeconds: Double, driving: Boolean, heat: Int, saving: Boolean, batteryPct: Int, charging: Boolean): Int =
        nativeTracking(handle, tSeconds, driving, heat, saving, batteryPct, charging)

    /** The raw signals have come for a while and say nothing about reflections on this phone. */
    val signalsUseless: Boolean get() = nativeUseless(handle)

    override fun close() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    private fun toEstimate(v: DoubleArray) = Estimate(v[0], v[1], v[2], v[3], v[4], v[5] != 0.0, v[6], v[7], v[8], v[9],
        Track.entries[v[10].toInt()], v[11], v[12])

    private external fun nativeCreate(): Long
    private external fun nativeDestroy(handle: Long)
    private external fun nativeUpdate(
        handle: Long, t: Double, lat: Double, lon: Double, acc: Double, speed: Double, bearing: Double,
    ): DoubleArray
    private external fun nativeMotion(handle: Long, readings: DoubleArray, count: Int)
    private external fun nativeSignals(handle: Long, t: Double, rows: DoubleArray, count: Int): Double
    private external fun nativeTracking(
        handle: Long, t: Double, driving: Boolean, heat: Int, saving: Boolean, batteryPct: Int, charging: Boolean,
    ): Int
    private external fun nativeUseless(handle: Long): Boolean
    private external fun nativePredict(handle: Long, t: Double): DoubleArray

    companion object {
        /** Numbers for each signal in [signals]. */
        const val SIGNAL = 8
    }
}
