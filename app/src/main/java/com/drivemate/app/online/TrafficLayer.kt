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

    /** The UK limit for a provider's km/h, or 0. */
    fun ukLimit(kmh: Double): Int = nativeUkLimit(kmh)

    /** Our word for a provider's lane arrow ("SLIGHT_RIGHT" is "slight_right"), or "". */
    fun laneArrow(name: String): String = nativeLaneArrow(name)

    /** [RoadFacts] placed along our route: limits as from, to, mph; lanes as from, to with their arrows beside. */
    class LaidFacts(
        val limits: DoubleArray, val laneAt: DoubleArray, val lanes: List<String>,
        /** What else, only to compare: from, to and kind, a text for each, and what was asked. */
        val roadAt: DoubleArray = DoubleArray(0), val roads: List<String> = emptyList(), val asked: Int = 0,
    )

    fun layFacts(ourRoute: DoubleArray, f: RoadFacts, /** An answer of its own, about tolls and the like. */ more: RoadFacts? = null): LaidFacts {
        fun lay(p: List<RoadFacts.Piece>, on: RoadFacts = f, value: (Int) -> Int) =
            nativeLay(ourRoute, on.points, IntArray(p.size) { p[it].start }, IntArray(p.size) { p[it].end }, IntArray(p.size, value))
        val limits = lay(f.limits) { f.limits[it].mph }
        val at = lay(f.lanes) { it }
        val n = at.size / 3
        var roadAt = DoubleArray(0)
        var roads = emptyList<String>()
        if (more != null && more.points.size >= 4) {
            // Where its answer runs along our route at all, in short pieces: what goes another way is not laid.
            val whole = more.points.size / 2 - 1
            val cover = (0 until whole step COVER).map { RoadFacts.Piece(it, minOf(it + COVER, whole)) }
            val all = cover + more.roads
            val laid = lay(all, more) { it }
            roads = List(laid.size / 3) { all[laid[3 * it + 2].toInt()].text }
            roadAt = DoubleArray(laid.size) { if (it % 3 == 2) all[laid[it].toInt()].kind.toDouble() else laid[it] }
        }
        return LaidFacts(limits, DoubleArray(2 * n) { at[it / 2 * 3 + it % 2] }, List(n) { f.lanes[at[3 * it + 2].toInt()].lanes }, roadAt, roads, if (more == null) 0 else more.asked)
    }

    /** The incidents that matter on our route, for [com.drivemate.app.engine.Navigation.setIncidents]. */
    fun layIncidents(ourRoute: DoubleArray, list: List<OnlineIncident>): DoubleArray =
        flat(list) { points, counts, categories, delays -> nativeLayIncidents(ourRoute, points, counts, categories, delays) }

    /** Whether [layIncidents] found a closed road. */
    fun closed(laid: DoubleArray): Boolean = laid.indices.any { it % 5 == 2 && laid[it].toInt() == 1 }

    /** Plans and reroutes go round these from now on. Returns how many roads they are on. Call off the main thread. */
    fun setLive(core: com.drivemate.app.engine.RoutingCore, list: List<OnlineIncident>): Int =
        flat(list) { points, counts, categories, delays -> nativeSetLive(core.nativeHandle, points, counts, categories, delays) }

    /** No live trouble is known any more. */
    fun clearLive() = nativeSetLive(0, DoubleArray(0), IntArray(0), IntArray(0), DoubleArray(0))

    /** An area to ask about. */
    data class Box(val south: Double, val west: Double, val north: Double, val east: Double)

    /** The areas to ask about for a trip, the start first. */
    fun tripBoxes(route: DoubleArray): List<Box> = nativeTripBoxes(route).toList().chunked(4).map { (s, w, n, e) -> Box(s, w, n, e) }

    /** How many metres of [other] are not on [route]. */
    fun newRoadM(route: DoubleArray, other: DoubleArray): Double = nativeNewRoad(route, other)

    private fun <T> flat(list: List<OnlineIncident>, use: (DoubleArray, IntArray, IntArray, DoubleArray) -> T): T {
        val points = DoubleArray(list.sumOf { it.points.size })
        var at = 0
        for (i in list) {
            i.points.copyInto(points, at)
            at += i.points.size
        }
        return use(points, IntArray(list.size) { list[it].points.size / 2 }, IntArray(list.size) { list[it].category },
            DoubleArray(list.size) { list[it].delayS })
    }

    /** Of TomTom's points in one piece of [layFacts]' cover. */
    private const val COVER = 10

    @JvmStatic private external fun nativeLay(ours: DoubleArray, theirs: DoubleArray, starts: IntArray, ends: IntArray, levels: IntArray): DoubleArray
    @JvmStatic private external fun nativeLevel(magnitude: Int, speedKmh: Double, closed: Boolean): Int
    @JvmStatic private external fun nativeUkLimit(kmh: Double): Int
    @JvmStatic private external fun nativeLaneArrow(name: String): String
    @JvmStatic private external fun nativeTiles(lat: Double, lon: Double): IntArray
    @JvmStatic private external fun nativeReadTile(data: ByteArray, z: Int, x: Int, y: Int): DoubleArray
    @JvmStatic private external fun nativeSetLive(core: Long, points: DoubleArray, counts: IntArray, categories: IntArray, delays: DoubleArray): Int
    @JvmStatic private external fun nativeTripBoxes(route: DoubleArray): DoubleArray
    @JvmStatic private external fun nativeNewRoad(route: DoubleArray, other: DoubleArray): Double
    @JvmStatic private external fun nativeLayIncidents(
        route: DoubleArray, points: DoubleArray, counts: IntArray, categories: IntArray, delays: DoubleArray,
    ): DoubleArray
}
