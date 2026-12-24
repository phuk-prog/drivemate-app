package com.drivemate.app.online

import com.drivemate.app.engine.Engine

/** The engine's traffic rules: provider pieces onto our route, which roads to colour, and how bad a piece is. */
object TrafficLayer {
    init {
        Engine.version // loads the native library
    }

    /** One tile of the map's roads. */
    data class TileId(val z: Int, val x: Int, val y: Int)

    /** Stretches of our route (metres): from, to, level. */
    fun lay(ourRoute: DoubleArray, t: TrafficResult): DoubleArray = nativeLay(ourRoute, t.points, t.starts, t.ends, t.levels)

    fun level(magnitude: Int, speedKmh: Double, closed: Boolean): Int = nativeLevel(magnitude, speedKmh, closed)

    /** The tiles of road traffic to have around a place, the car's own first. */
    fun tilesAround(lat: Double, lon: Double): List<TileId> =
        nativeTiles(lat, lon).toList().chunked(3).map { (z, x, y) -> TileId(z, x, y) }

    /** The troubled roads in a tile, for [com.drivemate.app.map.MapEngine.setRoadTraffic]. Throws IOException when damaged. */
    fun readTile(bytes: ByteArray, t: TileId): DoubleArray = nativeReadTile(bytes, t.z, t.x, t.y)

    /** The incidents that matter on our route, for [com.drivemate.app.engine.Navigation.setIncidents]. */
    fun layIncidents(ourRoute: DoubleArray, list: List<OnlineIncident>): DoubleArray {
        val points = DoubleArray(list.sumOf { it.points.size })
        var at = 0
        for (i in list) {
            i.points.copyInto(points, at)
            at += i.points.size
        }
        return nativeLayIncidents(ourRoute, points, IntArray(list.size) { list[it].points.size / 2 }, IntArray(list.size) { list[it].category },
            DoubleArray(list.size) { list[it].delayS })
    }

    @JvmStatic private external fun nativeLay(ours: DoubleArray, theirs: DoubleArray, starts: IntArray, ends: IntArray, levels: IntArray): DoubleArray
    @JvmStatic private external fun nativeLevel(magnitude: Int, speedKmh: Double, closed: Boolean): Int
    @JvmStatic private external fun nativeTiles(lat: Double, lon: Double): IntArray
    @JvmStatic private external fun nativeReadTile(data: ByteArray, z: Int, x: Int, y: Int): DoubleArray
    @JvmStatic private external fun nativeLayIncidents(
        route: DoubleArray, points: DoubleArray, counts: IntArray, categories: IntArray, delays: DoubleArray,
    ): DoubleArray
}
