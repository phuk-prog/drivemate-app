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
        m.setCarParks(carParks)
        m.setEnds(ends)
        m.setTerrain(terrain.takeIf { layers.hills })
        m.wantsBuildings = layers.buildings
        m.wantsImmersive = layers.immersive
        m.setStreetNames(layers.streets)
        m.setCarIcon(icon)
        m.setCalm(calm)
        m.setRoute(route)
        m.setLanes(lanes)
        m.setMarkers(if (route == null) DoubleArray(0) else shown(markers))
        m.setNextRoad(nextRoad)
        m.setTarget(target.first, target.second)
        m.setAlternatives(alternatives)
        m.setTraffic(lines())
        m.setRoadTraffic(if (layers.traffic) roadTraffic else DoubleArray(0))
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
        differs = emptyList()
        maps.forEach {
            it.setRoute(latLon)
            it.setLanes(lanes) // before the markers: it moves the route's line into its lane
            it.setMarkers(if (latLon == null) DoubleArray(0) else shown(marks))
        }
    }

    /** The same route, with more on it: the landmarks that turns are told by. */
    @Synchronized
    fun setMarkers(marks: DoubleArray) {
        if (route == null) return
        markers = marks
        maps.forEach { it.setMarkers(shown(marks)) }
    }

    /** The lanes of the route have changed: TomTom has answered. */
    @Synchronized
    fun setLanes(lanesOnRoad: ByteArray) {
        if (route == null || lanesOnRoad.contentEquals(lanes)) return
        lanes = lanesOnRoad
        maps.forEach {
            it.setLanes(lanes)
            it.setMarkers(shown(markers))
            it.setTraffic(lines())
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

    private var carParks: File? = null
    private var ends = Ends.NONE

    @Synchronized
    fun setCarParks(file: File?) {
        carParks = file
        maps.forEach { it.setCarParks(file) }
    }

    /** The dots and the ways into the car park at either end of the route on the map. */
    @Synchronized
    fun setEnds(e: Ends) {
        if (e === ends) return
        ends = e
        maps.forEach { it.setEnds(e) }
    }

    private var terrain: File? = null

    /** Heights of the ground, once their file is on the phone. */
    @Synchronized
    fun setTerrain(file: File?) {
        if (file == terrain) return
        terrain = file
        maps.forEach { it.setTerrain(file.takeIf { layers.hills }) }
    }

    private var icon = com.drivemate.app.data.CarIcon.Arrow

    @Synchronized
    fun setCarIcon(i: com.drivemate.app.data.CarIcon) {
        if (i == icon) return
        icon = i
        maps.forEach { it.setCarIcon(i) }
    }

    private var layers = com.drivemate.app.data.MapLayers()
    private var differs = emptyList<com.drivemate.app.engine.Navigation.Ahead>()

    /** Where TomTom's map and ours disagree on this route: a sign at the start of each, and the stretch in violet. */
    @Synchronized
    fun setDiffers(l: List<com.drivemate.app.engine.Navigation.Ahead>) {
        differs = l
        maps.forEach {
            it.setMarkers(if (route == null) DoubleArray(0) else shown(markers))
            it.setTraffic(lines())
        }
    }

    /** What is drawn on the route: the differences, and over them the traffic, which matters more. */
    private fun lines(): DoubleArray =
        (if (layers.differs) differs.flatMap { listOf(it.fromM, it.toM, DIFFERS_LEVEL) }.toDoubleArray() else DoubleArray(0)) + if (layers.traffic) traffic else DoubleArray(0)

    /** Not what the driver does not want drawn. */
    private fun wanted(kind: Int) = (layers.cameras || kind != RouteMarkers.CAMERA) && (layers.limits || kind !in 4_001..4_199)

    /** The markers, without the cameras and the signs where the driver does not want them drawn. */
    private fun shown(m: DoubleArray): DoubleArray =
        (if (layers.cameras && layers.limits) m else (0 until m.size / 2).filter { wanted(m[2 * it].toInt()) }.flatMap { listOf(m[2 * it], m[2 * it + 1]) }.toDoubleArray()) +
            if (layers.differs) differs.flatMap { listOf(RouteMarkers.DIFFERS.toDouble(), it.fromM) }.toDoubleArray() else DoubleArray(0)

    /** What the driver wants to see over the roads: at once, on every map. */
    @Synchronized
    fun setLayers(l: com.drivemate.app.data.MapLayers) {
        if (l == layers) return
        layers = l
        maps.forEach {
            it.wantsBuildings = l.buildings
            it.wantsImmersive = l.immersive
            it.setStreetNames(l.streets)
            it.setTerrain(terrain.takeIf { l.hills })
            it.setMarkers(if (route == null) DoubleArray(0) else shown(markers))
            it.setTraffic(lines())
            it.setRoadTraffic(if (l.traffic) roadTraffic else DoubleArray(0))
        }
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
        maps.forEach { it.setTraffic(lines()) }
    }

    /** Troubled roads round about; they stay when the route changes. */
    @Synchronized
    fun setRoadTraffic(roads: DoubleArray) {
        if (roads.contentEquals(roadTraffic)) return
        roadTraffic = roads
        if (layers.traffic) maps.forEach { it.setRoadTraffic(roads) }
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
        /** The engine's colour for a difference, after slow, stopped and closed. */
        const val DIFFERS_LEVEL = 4.0

        /** Just the pin at the end of the route (its distance is past any route's end). */
        val DESTINATION_ONLY = doubleArrayOf(RouteMarkers.DESTINATION.toDouble(), 1e8)
    }
}
