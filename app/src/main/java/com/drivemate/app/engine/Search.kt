package com.drivemate.app.engine

import java.io.IOException

/** Offline search over one or more DriveMate search files (the UK file, plus detailed regions later). */
class Search : AutoCloseable {
    enum class Kind { City, Town, Suburb, Village, Hamlet, Locality, Street, Postcode, Poi, Address }

    data class Result(
        val name: String,
        val area: String,
        val kind: Kind,
        val lat: Double,
        val lon: Double,
        /** From where the search was made, or negative when unknown. */
        val distanceM: Double,
    )

    private val files = mutableListOf<Long>()

    init {
        Engine.version // loads the native library
    }

    @Synchronized
    @Throws(IOException::class)
    fun add(path: String) {
        files += nativeOpen(path)
    }

    @Synchronized
    fun isEmpty() = files.isEmpty()

    @Synchronized
    fun query(text: String, nearLat: Double?, nearLon: Double?, limit: Int = 20): List<Result> {
        if (files.isEmpty()) return emptyList()
        val texts = arrayOfNulls<ByteArray>(1)
        val v = nativeQuery(
            files.toLongArray(), text.toByteArray(Charsets.UTF_8), nearLat ?: 0.0, nearLon ?: 0.0,
            nearLat != null && nearLon != null, limit, texts,
        )
        val strings = split(texts[0] ?: ByteArray(0))
        return (0 until v.size / 4).map { i ->
            Result(
                name = strings.getOrElse(2 * i) { "" }, area = strings.getOrElse(2 * i + 1) { "" },
                kind = Kind.entries.getOrElse(v[4 * i].toInt()) { Kind.Locality },
                lat = v[4 * i + 1], lon = v[4 * i + 2], distanceM = v[4 * i + 3],
            )
        }
    }

    /** Places to go of these kinds ("Petrol station", "Car park", "EV charging") near a point, nearest first. */
    @Synchronized
    fun nearby(kinds: List<String>, lat: Double, lon: Double, radiusM: Double = 10_000.0, limit: Int = 20): List<Result> {
        if (files.isEmpty()) return emptyList()
        val texts = arrayOfNulls<ByteArray>(1)
        val v = nativeNearby(files.toLongArray(), kinds.joinToString("\n").toByteArray(Charsets.UTF_8), lat, lon, radiusM, limit, texts)
        val strings = split(texts[0] ?: ByteArray(0))
        return (0 until v.size / 4).map { i ->
            Result(strings.getOrElse(2 * i) { "" }, strings.getOrElse(2 * i + 1) { "" }, Kind.Poi, v[4 * i + 1], v[4 * i + 2], v[4 * i + 3])
        }
    }

    /** The town or village a point is in or near, "" if none (call off the main thread). */
    @Synchronized
    fun nearestPlace(lat: Double, lon: Double): String =
        if (files.isEmpty()) "" else String(nativeNearestPlace(files.toLongArray(), lat, lon), Charsets.UTF_8)

    private fun split(b: ByteArray): List<String> {
        val out = ArrayList<String>()
        var start = 0
        for (i in b.indices) if (b[i] == 0.toByte()) {
            out += String(b, start, i - start, Charsets.UTF_8)
            start = i + 1
        }
        return out
    }

    @Synchronized
    override fun close() {
        files.forEach(::nativeClose)
        files.clear()
    }

    private companion object {
        @JvmStatic external fun nativeNearestPlace(files: LongArray, lat: Double, lon: Double): ByteArray
        @JvmStatic external fun nativeOpen(path: String): Long
        @JvmStatic external fun nativeClose(h: Long)
        @JvmStatic external fun nativeNearby(
            files: LongArray, kinds: ByteArray, lat: Double, lon: Double, radius: Double, limit: Int, texts: Array<ByteArray?>,
        ): DoubleArray
        @JvmStatic external fun nativeQuery(
            files: LongArray, query: ByteArray, lat: Double, lon: Double, hasNear: Boolean, limit: Int, texts: Array<ByteArray?>,
        ): DoubleArray
    }
}
