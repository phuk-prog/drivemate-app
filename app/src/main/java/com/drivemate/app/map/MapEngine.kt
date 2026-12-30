package com.drivemate.app.map

import android.content.Context
import android.content.res.AssetFileDescriptor
import com.drivemate.app.engine.Engine
import java.io.File
import java.io.IOException

/** A place to draw on the map. [kind]: of [RouteMarkers]; [price]: written under it, or "". */
class MapPlace(val kind: Int, val name: String, val area: String, val lat: Double, val lon: Double, val price: String = "")

/**
 * The engine's map: map files, route, car and camera. One per app; the map
 * view on screen draws it. Thread-safe except [render], which the GL thread calls.
 */
class MapEngine(private val context: Context) : AutoCloseable {
    private var handle: Long
    private var bundled: AssetFileDescriptor? = null
    private var lastHeading = 0.0

    /**
     * The labels of a picture, for the overlay. Used again for the next one, so that a picture makes nothing anew:
     * only the first [count] hold. [data] has [STRIDE] numbers each: kind, x, y, angle, size, alpha, the text's number, and how a name bends ([CurvedName]).
     */
    class Labels {
        var count = 0
            internal set
        internal var data = FloatArray(64 * STRIDE)
        internal var texts = arrayOfNulls<String>(64)
        fun text(i: Int): String = texts[i]!!
    }

    // The words on the map by the engine's number for them: made into a String once, not for every picture. (GL thread only.)
    private val names = arrayOfNulls<String>(NAMES)
    private val nameIds = IntArray(NAMES) { -1 }

    init {
        Engine.version // loads the native library
        handle = nativeCreate()
    }

    /**
     * Opens the map files: the UK overview built into the app, then each detailed
     * region on the phone. Returns problems found (a damaged file is skipped).
     */
    @Synchronized
    fun loadFiles(regions: List<File>): List<String> {
        val problems = mutableListOf<String>()
        nativeClearFiles(handle)
        if (bundled == null) {
            bundled = try {
                context.assets.openFd(BUNDLED_ASSET)
            } catch (_: IOException) {
                null // a build without the map asset: regions only
            }
        }
        bundled?.let { fd ->
            nativeAddFd(handle, fd.parcelFileDescriptor.fd, fd.startOffset, fd.length)?.let { problems += "UK overview: $it" }
        }
        for (f in regions) nativeAddFile(handle, f.path)?.let { problems += "${f.name}: $it" }
        return problems
    }

    /** The map's colours, in the engine's order. */
    enum class Look { Day, Night, Black, Sun }

    /** The place driven to: its building stands out. NaN: none, or it is not known to the house. */
    fun setTarget(lat: Double, lon: Double) = nativeSetTarget(handle, lat, lon)

    /** The file with the heights of the ground, for the shade of hills; null or missing: it is flat. */
    fun setTerrain(file: File?) = nativeSetTerrain(handle, file?.path.orEmpty())

    /** Pictures from above under the roads ([Pictures]). */
    fun setPictures(on: Boolean) = nativeSetPictures(handle, on)

    /** Those that are missing now: zoom, x, y, and so on, the nearest first. */
    fun wantedPictures(): IntArray = nativeWantedPictures(handle)

    fun addPicture(z: Int, x: Int, y: Int, width: Int, height: Int, rgba: ByteArray) = nativeAddPicture(handle, z, x, y, width, height, rgba)

    /** The file with the heights of buildings; null or missing: they are flat. */
    fun setHeights(file: File?) = nativeSetHeights(handle, file?.path.orEmpty())

    /** The file with car parks; null or missing: none are drawn. */
    fun setCarParks(file: File?) = nativeSetCarParks(handle, file?.path.orEmpty())

    /** Ways into the car park at the end of the route, the lines of dots before and after it, and where the pin stands. */
    fun setEnds(e: Ends) = nativeSetEnds(handle, e.gates, e.leads, e.lat, e.lon)

    /** What the camera is doing, in the engine's order (dm::map::CameraMode). */
    enum class CameraMode { Idle, Preview, Overview, Cruise, Junction, Manual, Arrival }

    /** In the last picture drawn. */
    val cameraMode: CameraMode get() = CameraMode.entries[nativeMode(handle)]

    /** One tilt all the way and slower zooming, for those whom a moving map makes ill. */
    fun setCalm(on: Boolean) = nativeSetCalm(handle, on)

    /** Tilted or flat, with the way ahead or north at the top. */
    fun setView(v: com.drivemate.app.data.MapView) = nativeSetView(handle, v.ordinal)

    /** What stands up on the map of a phone so warm ([Heat.level]): trees and windows go first, then buildings, and the view itself last. The engine
     *  makes them faint near turns and painted lanes by itself. */
    fun setWarmth(level: Int) {
        nativeSetBuildings(handle, level <= 1 && wantsBuildings)
        nativeSetImmersive(handle, wantsImmersive && wantsBuildings, level <= 2 && wantsImmersive, level >= 1)
    }

    /** Lights, crossings and bridges stand on the road, and every building has a height. */
    @Volatile var wantsImmersive = true

    /** The driver wants them at all. */
    @Volatile var wantsBuildings = true

    /** What stands for the car. */
    fun setCarIcon(i: com.drivemate.app.data.CarIcon) = nativeSetCarIcon(handle, i.ordinal)

    fun setLook(look: Look) = nativeSetTheme(handle, look.ordinal)

    /** Route points as lat, lon, lat, lon, ...; null clears the route. */
    fun setRoute(latLon: DoubleArray?) = nativeSetRoute(handle, latLon)

    /** Things on the route, as [RouteMarkers] kind and metres along it, in pairs. Call after [setRoute]. */
    fun setMarkers(pairs: DoubleArray) {
        val n = pairs.size / 2
        nativeSetMarkers(handle, IntArray(n) { pairs[2 * it].toInt() }, DoubleArray(n) { pairs[2 * it + 1] })
    }

    /** The lanes to draw on the road before the junctions of the route just set ([com.drivemate.app.engine.Navigation.routeLanes]). */
    fun setLanes(lanes: ByteArray) = nativeSetLanes(handle, lanes)

    /** Fuel, parking and the like round about, drawn while nobody is being guided. */
    fun setPlaces(l: List<MapPlace>) = nativeSetPlaces(handle, IntArray(l.size) { l[it].kind }, DoubleArray(l.size * 2) { if (it % 2 == 0) l[it / 2].lat else l[it / 2].lon },
        l.joinToString("\n") { it.price }.toByteArray(Charsets.UTF_8))

    /** The names of streets, close up. */
    fun setStreetNames(on: Boolean) = nativeSetStreetNames(handle, on)

    /** The size of the last picture, in pixels; 0 before the first. */
    @Volatile var width = 0
        private set
    @Volatile var height = 0
        private set

    /** The road after the next turn, shown on a plate there; "" for none. */
    fun setNextRoad(name: String) = nativeSetNextRoad(handle, name.toByteArray(Charsets.UTF_8))

    /** Other routes, drawn grey under the route (route preview); null clears them. */
    fun setAlternatives(routes: List<DoubleArray>?) = nativeSetAlternatives(handle, routes?.toTypedArray())

    /** Shows these routes' area flat inside what the cards leave free: top and bottom as fractions of the screen's height, left of its width. */
    fun showRoutes(routes: List<DoubleArray>, topFrac: Float, bottomFrac: Float, leftFrac: Float = 0f) {
        var s = 90.0
        var w = 180.0
        var n = -90.0
        var e = -180.0
        for (r in routes) for (i in 0 until r.size / 2) {
            s = minOf(s, r[2 * i]); n = maxOf(n, r[2 * i])
            w = minOf(w, r[2 * i + 1]); e = maxOf(e, r[2 * i + 1])
        }
        _moved.value = false
        if (s <= n) nativeShowBox(handle, s, w, n, e, topFrac, bottomFrac, leftFrac)
    }

    /** Live traffic on the route: from/to (metres along it) and level (1 slow, 2 stopped) triples; empty clears. */
    fun setTraffic(stretches: DoubleArray) {
        val n = stretches.size / 3
        nativeSetTraffic(handle, DoubleArray(n) { stretches[3 * it] }, DoubleArray(n) { stretches[3 * it + 1] }, IntArray(n) { stretches[3 * it + 2].toInt() })
    }

    /** Troubled roads round about ([com.drivemate.app.online.RoadTraffic]), under the route; empty clears. */
    fun setRoadTraffic(roads: DoubleArray) = nativeSetRoadTraffic(handle, roads)

    private val _moved = kotlinx.coroutines.flow.MutableStateFlow(false)
    /** The map has been moved by hand and is not back yet. */
    val moved: kotlinx.coroutines.flow.StateFlow<Boolean> = _moved

    /** Back to following the car. */
    /** Where places (lat, lon, ...) are on the screen now: x, y, ... in pixels; null before the first picture. */
    fun screenAt(latLon: DoubleArray): FloatArray? = nativeScreenAt(handle, latLon)
    fun pointAt(x: Float, y: Float) = nativePointAt(handle, x, y)
    fun gesture(x: Float, y: Float, dx: Float, dy: Float, scale: Float) {
        _moved.value = true
        touchedAt = android.os.SystemClock.uptimeMillis()
        nativeGesture(handle, x, y, dx, dy, scale)
    }
    fun recentre() { _moved.value = false; nativeRecentre(handle) }
    fun follow() { _moved.value = false; nativeFollow(handle) }

    /** Looking around (Home): flatter, at [zoom]. Off: the driving view, zoom by speed. */
    fun setBrowse(on: Boolean, zoom: Double = 15.8) = nativeSetBrowse(handle, on, zoom)

    /** A position for the car. [onRoute]: [lat]/[lon] is its place on the route, [alongM] along it. */
    fun updateCar(
        tSeconds: Double, lat: Double, lon: Double, speedMps: Double, headingDeg: Double, onRoute: Boolean, alongM: Double,
        /** Where the next turn is along the route (zoom in and draw its arrow), or -1. */
        nextTurnAtM: Double = -1.0,
        /** Where that turn is done (a roundabout's exit), or -1. */
        nextTurnEndM: Double = -1.0,
        /** A slip-road exit or fork on a fast road: zoom in further. */
        closeUp: Boolean = false,
        /** The road's speed limit, 0 when not known. */
        limitMph: Int = 0,
        /** Where the drive ends along the route, or -1. */
        arriveAtM: Double = -1.0,
    ) {
        // Below walking pace the GPS heading wanders: keep the last good one.
        if (speedMps > 1.5 && !headingDeg.isNaN()) lastHeading = headingDeg
        nativeUpdateCar(handle, tSeconds, lat, lon, speedMps, lastHeading, onRoute, alongM, nextTurnAtM, nextTurnEndM, closeUp, limitMph, arriveAtM)
        toldNs = System.nanoTime()
        // Moved by hand a while ago, and driving: back to the car, whatever the screen is doing. Without it the driver is off his own map.
        if (_moved.value && onRoute && speedMps > 2.0 && android.os.SystemClock.uptimeMillis() - touchedAt > BACK_MS) recentre()
        val toTurn = nextTurnAtM - alongM
        pace = when {
            speedMps < 0.5 -> Pace.Still
            !onRoute || (nextTurnAtM >= 0 && toTurn < maxOf(300.0, speedMps * 18)) -> Pace.Busy
            speedMps > 22 -> Pace.Straight
            else -> Pace.Driving
        }
    }

    /** How often the picture needs drawing now. */
    enum class Pace { Still, Straight, Driving, Busy }
    @Volatile var pace = Pace.Driving
        private set
    @Volatile private var touchedAt = 0L
    @Volatile private var toldNs = 0L

    /** GL thread: when the car's newest position was given, once; 0 when it has been drawn already. */
    internal fun newlyTold(): Long { val t = toldNs; if (t != 0L) toldNs = 0L; return t }

    /** The driver has just moved the map by hand. */
    val touched get() = android.os.SystemClock.uptimeMillis() - touchedAt < 1500

    // Only one map view draws at a time: the newest one to get a GL surface.
    // (When the screen changes, the old view's GL thread can still be finishing a frame.)
    private val renderLock = Any()
    private var owner: Any? = null

    /** GL thread: [view] has a new GL context and draws from now on. */
    internal fun claim(view: Any) = synchronized(renderLock) {
        owner = view
        if (handle != 0L) nativeContextLost(handle, number(view))
    }

    /** GL thread of [view], for the last time: what it has on the GPU goes. [current]: its context can still be used. */
    internal fun leave(view: Any, current: Boolean = true) = synchronized(renderLock) {
        if (handle != 0L && current) nativeLeave(handle, number(view))
        if (owner === view) owner = null
        views.remove(view)
        Unit
    }

    private val views = java.util.IdentityHashMap<Any, Long>()
    private var viewCount = 0L
    private fun number(view: Any): Long = views.getOrPut(view) { ++viewCount }

    /** GL thread. Fills [into] with the labels to draw; false when another view owns the map, or it is closed. */
    internal fun render(
        view: Any, tSeconds: Double, width: Int, height: Int, density: Float, centerY: Float, keepClear: FloatArray,
        centerX: Float = 0.5f, into: Labels,
    ): Boolean = synchronized(renderLock) {
        if (owner !== view || handle == 0L) return false
        this.width = width
        this.height = height
        nativeRender(handle, tSeconds, width, height, density, centerY, keepClear, centerX)
        labels(into)
        return true
    }

    private fun labels(l: Labels) {
        var n = nativeLabels(handle, l.data)
        if (n * STRIDE > l.data.size) { // more than ever before: nothing was written, and there is room from now on
            l.data = FloatArray(n * 2 * STRIDE)
            l.texts = arrayOfNulls(n * 2)
            n = nativeLabels(handle, l.data)
        }
        for (i in 0 until n) {
            val id = l.data[i * STRIDE + 6].toInt()
            val slot = id % NAMES
            if (nameIds[slot] != id) {
                names[slot] = String(nativeLabelText(handle, id), Charsets.UTF_8)
                nameIds[slot] = id
            }
            l.texts[i] = names[slot]
        }
        l.count = n
    }

    @Synchronized
    override fun close() = synchronized(renderLock) {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
        bundled?.close()
        bundled = null
    }

    companion object {
        /** So long after the last touch the map goes back to the car. */
        const val BACK_MS = 6000L
        /** Numbers to a label, as the engine's LabelFrame writes them. */
        const val STRIDE = 8
        private const val NAMES = 4096
        const val BUNDLED_ASSET = "maps/uk-base.pmtiles"

        @JvmStatic private external fun nativeCreate(): Long
        @JvmStatic private external fun nativeDestroy(h: Long)
        @JvmStatic private external fun nativeAddFile(h: Long, path: String): String?
        @JvmStatic private external fun nativeAddFd(h: Long, fd: Int, offset: Long, length: Long): String?
        @JvmStatic private external fun nativeClearFiles(h: Long)
        @JvmStatic private external fun nativeSetHeights(h: Long, path: String)
        @JvmStatic private external fun nativeSetTerrain(h: Long, path: String)
        @JvmStatic private external fun nativeSetBuildings(h: Long, on: Boolean)
        @JvmStatic private external fun nativeSetTarget(h: Long, lat: Double, lon: Double)
    @JvmStatic private external fun nativeSetTheme(h: Long, theme: Int)
        @JvmStatic private external fun nativeSetRoute(h: Long, latLon: DoubleArray?)
        @JvmStatic private external fun nativeSetMarkers(h: Long, kinds: IntArray, along: DoubleArray)
        @JvmStatic private external fun nativeSetLanes(h: Long, utf8: ByteArray)
        @JvmStatic private external fun nativeSetNextRoad(h: Long, utf8: ByteArray)
        @JvmStatic private external fun nativeSetPlaces(h: Long, kinds: IntArray, latLon: DoubleArray, texts: ByteArray)
        @JvmStatic private external fun nativeSetStreetNames(h: Long, on: Boolean)
        @JvmStatic private external fun nativeUpdateCar(
            h: Long, t: Double, lat: Double, lon: Double, speed: Double, heading: Double, onRoute: Boolean, along: Double,
            nextTurnAt: Double, nextTurnEnd: Double, closeUp: Boolean, limitMph: Int, arriveAt: Double,
        )
        @JvmStatic private external fun nativeSetZoom(h: Long, zoom: Double)
        @JvmStatic private external fun nativeSetAlternatives(h: Long, routes: Array<DoubleArray>?)
        @JvmStatic private external fun nativeShowBox(h: Long, s: Double, w: Double, n: Double, e: Double, top: Float, bottom: Float, left: Float)
        @JvmStatic private external fun nativePointAt(h: Long, x: Float, y: Float): DoubleArray?
        @JvmStatic private external fun nativeScreenAt(h: Long, latLon: DoubleArray): FloatArray?
        @JvmStatic private external fun nativeGesture(h: Long, x: Float, y: Float, dx: Float, dy: Float, scale: Float)
        @JvmStatic private external fun nativeRecentre(h: Long)
        @JvmStatic private external fun nativeFollow(h: Long)
        @JvmStatic private external fun nativeSetBrowse(h: Long, browse: Boolean, zoom: Double)
        @JvmStatic private external fun nativeSetTraffic(h: Long, from: DoubleArray, to: DoubleArray, levels: IntArray)
        @JvmStatic private external fun nativeSetImmersive(h: Long, guess: Boolean, now: Boolean, bare: Boolean)
        @JvmStatic private external fun nativeSetCarParks(h: Long, path: String)
        @JvmStatic private external fun nativeSetEnds(h: Long, gates: DoubleArray, leads: DoubleArray, lat: Double, lon: Double)
        @JvmStatic private external fun nativeSetPictures(h: Long, on: Boolean)
        @JvmStatic private external fun nativeWantedPictures(h: Long): IntArray
        @JvmStatic private external fun nativeAddPicture(h: Long, z: Int, x: Int, y: Int, width: Int, height: Int, rgba: ByteArray)
        @JvmStatic private external fun nativeSetRoadTraffic(h: Long, roads: DoubleArray)
        @JvmStatic private external fun nativeSetCalm(h: Long, on: Boolean)
        @JvmStatic private external fun nativeSetCarIcon(h: Long, icon: Int)
        @JvmStatic private external fun nativeSetView(h: Long, view: Int)
        @JvmStatic private external fun nativeMode(h: Long): Int
        @JvmStatic private external fun nativeContextLost(h: Long, who: Long)
        @JvmStatic private external fun nativeLeave(h: Long, who: Long)
        @JvmStatic private external fun nativeRender(
            h: Long, t: Double, width: Int, height: Int, density: Float, centerY: Float, keepClear: FloatArray, centerX: Float,
        ): Boolean
        @JvmStatic private external fun nativeLabels(h: Long, into: FloatArray): Int
        @JvmStatic private external fun nativeLabelText(h: Long, id: Int): ByteArray
    }
}
