package com.drivemate.app.map

import com.drivemate.app.engine.Engine

/** Display data only. Coordinates are normalised Mercator; parts preserve holes and disjoint lines. */
class MapFeature(
    val kind: Int, val type: Int, val heightM: Double, val name: String,
    val xy: DoubleArray, val parts: IntArray, val bridge: Boolean, val tunnel: Boolean,
)

object MapEngine {
    init { Engine.version } // load the shared JNI library
    external fun decode(data: ByteArray, z: Int, x: Int, y: Int): Array<MapFeature>
    /** xyz triples, world Mercator x/y and height in metres -> screen x/y pairs. NaN = behind camera. */
    external fun project(xyz: DoubleArray, lat: Double, lon: Double, zoom: Double, bearing: Double,
                         pitch: Double, width: Int, height: Int, anchor: Double): FloatArray
    external fun cover(lat: Double, lon: Double, zoom: Double, bearing: Double, pitch: Double,
                       width: Int, height: Int, anchor: Double, sourceZoom: Int): IntArray
    external fun smooth(previous: DoubleArray, target: DoubleArray, dt: Double): DoubleArray
    external fun pan(lat: Double, lon: Double, zoom: Double, bearing: Double, pitch: Double,
                     width: Int, height: Int, anchor: Double, dx: Double, dy: Double): DoubleArray
}
