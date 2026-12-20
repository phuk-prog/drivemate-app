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
    private var alternatives: List<DoubleArray>? = null
    private var traffic = DoubleArray(0)
    private var overview: Triple<List<DoubleArray>, Float, Float>? = null
    private var car: (MapEngine) -> Unit = {}

    @Synchronized
    fun add(m: MapEngine) {
        maps += m
        m.loadFiles(files)
        m.setRoute(route)
        m.setAlternatives(alternatives)
        m.setTraffic(traffic)
        overview?.let { (r, t, b) -> m.showRoutes(r, t, b) } ?: m.follow()
        car(m)
    }

    @Synchronized
    fun remove(m: MapEngine) {
        maps -= m
    }

    @Synchronized
    fun loadFiles(regions: List<File>) {
        files = regions
        maps.forEach { it.loadFiles(regions).forEach { p -> android.util.Log.w("DriveMate", "Map file: $p") } }
    }

    @Synchronized
    fun setRoute(latLon: DoubleArray?) {
        route = latLon
        traffic = DoubleArray(0)
        maps.forEach { it.setRoute(latLon) }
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

    @Synchronized
    fun showRoutes(routes: List<DoubleArray>, topFrac: Float, bottomFrac: Float) {
        overview = Triple(routes, topFrac, bottomFrac)
        maps.forEach { it.showRoutes(routes, topFrac, bottomFrac) }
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
    ) {
        car = { it.updateCar(tSeconds, lat, lon, speedMps, headingDeg, onRoute, alongM, nextTurnAtM, nextTurnEndM, closeUp) }
        maps.forEach(car)
    }
}
