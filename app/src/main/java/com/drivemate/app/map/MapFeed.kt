package com.drivemate.app.map

import java.io.File

/**
 * Sends the same route, car, traffic and view to every map that is drawing:
 * the phone's, and the car screen's when Android Auto is connected. A map that
 * joins later is brought up to date.
 */
class MapFeed {
    private val maps = mutableListOf<MapEngine>()
    private var files: List<File> = emptyList()
    private var route: DoubleArray? = null
    private var markers = DESTINATION_ONLY
    private var lanes = ByteArray(0)
    private var nextRoad = ""
    private var alternatives: List<DoubleArray>? = null
    private var traffic = DoubleArray(0)
    private var roadTraffic = DoubleArray(0)
    private var overview: Pair<List<DoubleArray>, FloatArray>? = null
    private var car: (MapEngine) -> Unit = {}

    @Synchronized
    fun add(m: MapEngine) {
        maps += m
        m.loadFiles(files)
        m.setHeights(heights)
        m.setTerrain(terrain)
        m.setCalm(calm)
        m.setRoute(route)
        m.setMarkers(if (route == null) DoubleArray(0) else markers)
        m.setLanes(lanes)
        m.setNextRoad(nextRoad)
        m.setTarget(target.first, target.second)
        m.setAlternatives(alternatives)
        m.setTraffic(traffic)
        m.setRoadTraffic(roadTraffic)
        overview?.let { (r, f) -> m.showRoutes(r, f[0], f[1], f[2]) } ?: m.follow()
        car(m)
    }

    @Synchronized
    fun remove(m: MapEngine) {
        maps -= m
    }

    @Synchronized
    fun loadFiles(regions: List<File>) {
        files = regions
        maps.forEach { it.loadFiles(regions) }
    }

    @Synchronized
    fun setRoute(latLon: DoubleArray?, marks: DoubleArray = DESTINATION_ONLY, lanesOnRoad: ByteArray = ByteArray(0)) {
        route = latLon
        lanes = lanesOnRoad
        markers = marks
        nextRoad = ""
        traffic = DoubleArray(0)
        maps.forEach {
            it.setRoute(latLon)
            it.setMarkers(if (latLon == null) DoubleArray(0) else marks)
            it.setLanes(lanes)
        }
    }

    private var heights: File? = null

    /** Heights of buildings, once their file is on the phone. */
    @Synchronized
    fun setHeights(file: File?) {
        if (file == heights) return
        heights = file
        maps.forEach { it.setHeights(file) }
    }

    private var terrain: File? = null

    /** Heights of the ground, once their file is on the phone. */
    @Synchronized
    fun setTerrain(file: File?) {
        if (file == terrain) return
        terrain = file
        maps.forEach { it.setTerrain(file) }
    }

    private var calm = false

    /** Less movement of the map itself: the driver's choice, or Android's for the whole phone. */
    @Synchronized
    fun setCalm(on: Boolean) {
        if (on == calm) return
        calm = on
        maps.forEach { it.setCalm(on) }
    }

    private var target = Double.NaN to Double.NaN

    /** The place driven to, when it is known to the house (NaN: not). */
    @Synchronized
    fun setTarget(lat: Double, lon: Double) {
        target = lat to lon
        maps.forEach { it.setTarget(lat, lon) }
    }

    /** The road after the next turn, for the plate on the map. */
    @Synchronized
    fun setNextRoad(name: String) {
        if (name == nextRoad) return
        nextRoad = name
        maps.forEach { it.setNextRoad(name) }
    }

    @Synchronized
    fun setAlternatives(routes: List<DoubleArray>?) {
        alternatives = routes
        maps.forEach { it.setAlternatives(routes) }
    }

    @Synchronized
    fun setTraffic(stretches: DoubleArray) {
        traffic = stretches
        maps.forEach { it.setTraffic(stretches) }
    }

    /** Troubled roads round about; they stay when the route changes. */
    @Synchronized
    fun setRoadTraffic(roads: DoubleArray) {
        if (roads.contentEquals(roadTraffic)) return
        roadTraffic = roads
        maps.forEach { it.setRoadTraffic(roads) }
    }

    @Synchronized
    fun showRoutes(routes: List<DoubleArray>, topFrac: Float, bottomFrac: Float, leftFrac: Float = 0f) {
        overview = routes to floatArrayOf(topFrac, bottomFrac, leftFrac)
        maps.forEach { it.showRoutes(routes, topFrac, bottomFrac, leftFrac) }
    }

    @Synchronized
    fun follow() {
        overview = null
        maps.forEach { it.follow() }
    }

    @Synchronized
    fun updateCar(
        tSeconds: Double, lat: Double, lon: Double, speedMps: Double, headingDeg: Double, onRoute: Boolean, alongM: Double,
        nextTurnAtM: Double = -1.0,
        nextTurnEndM: Double = -1.0,
        closeUp: Boolean = false,
        limitMph: Int = 0,
        arriveAtM: Double = -1.0,
    ) {
        car = { it.updateCar(tSeconds, lat, lon, speedMps, headingDeg, onRoute, alongM, nextTurnAtM, nextTurnEndM, closeUp, limitMph, arriveAtM) }
        maps.forEach(car)
    }

    private companion object {
        /** Just the pin at the end of the route (its distance is past any route's end). */
        val DESTINATION_ONLY = doubleArrayOf(RouteMarkers.DESTINATION.toDouble(), 1e8)
    }
}
