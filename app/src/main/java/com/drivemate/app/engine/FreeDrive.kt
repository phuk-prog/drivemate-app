package com.drivemate.app.engine

/**
 * Driving with no destination: the road the car is surely on, its limit, and the cameras further along that road. No route, and so no
 * arrival time. Not thread-safe: use from one thread.
 */
class FreeDrive(core: RoutingCore, ways: WayDetails) : AutoCloseable {
    data class State(
        /** The car is on this road and nothing else fits as well; otherwise nothing is known. */
        val sure: Boolean = false,
        val road: String = "", val ref: String = "", val refStyle: Navigation.RefStyle = Navigation.RefStyle.None,
        /** 0: not known. */
        val limitMph: Int = 0,
        val lat: Double = 0.0, val lon: Double = 0.0,
        /** To the next speed camera along this road, or -1. */
        val nextCameraM: Double = -1.0, val averageCameras: Boolean = false,
        val say: List<String> = emptyList(),
        /** What else is ahead on this road, the nearest of each kind. */
        val spots: List<com.drivemate.app.data.RoadSpot> = emptyList(),
        /** Along a one-way road against its traffic, as far as can be told. */
        val wrongWay: Boolean = false,
    )

    private var handle = nativeCreate(core.nativeHandle, ways.nativeHandle)

    fun update(e: GpsFilter.Estimate, leadS: Double, cameras: Boolean): State {
        val v = nativeUpdate(handle, e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, e.track.ordinal, leadS, cameras)
        val t = nativeTexts(handle)
        return State(v[0] != 0.0, t[0], t[1], Navigation.RefStyle.entries[v[1].toInt()], v[2].toInt(), v[3], v[4], v[5], v[6] != 0.0, t.drop(2), com.drivemate.app.data.RoadSpot.read(v, 8), v[7] != 0.0)
    }

    override fun close() {
        if (handle != 0L) nativeDestroy(handle)
        handle = 0L
    }

    private external fun nativeCreate(core: Long, ways: Long): Long
    private external fun nativeDestroy(h: Long)
    private external fun nativeUpdate(h: Long, t: Double, lat: Double, lon: Double, speed: Double, heading: Double, track: Int, leadS: Double, cameras: Boolean): DoubleArray
    private external fun nativeTexts(h: Long): Array<String>
}
