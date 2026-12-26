package com.drivemate.app.routing

import android.content.Context
import android.util.AtomicFile
import com.drivemate.app.engine.Engine
import com.drivemate.app.online.OnlineIncident
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/**
 * Stretches of road the driver has said to keep off for now: a closed road, a crash, a flood. Only in the direction they were
 * driving, only on this phone, and only for an hour. Routes go round them as they do round a closure from live traffic.
 */
class RoadBlocks(context: Context, private val now: () -> Long = System::currentTimeMillis) {
    /** [points]: lat, lon, ... in the direction of travel. */
    class Block(val points: DoubleArray, val untilMs: Long)

    private val file = AtomicFile(File(context.filesDir, "blocks.json"))
    private val _all = MutableStateFlow(load())
    val all: StateFlow<List<Block>> = _all.asStateFlow()

    private fun load(): List<Block> = runCatching {
        val a = JSONArray(String(file.readFully()))
        (0 until a.length()).map { a.getJSONObject(it) }.map { o -> o.getJSONArray("p").let { p -> Block(DoubleArray(p.length()) { p.getDouble(it) }, o.getLong("until")) } }
            .filter { it.untilMs > now() && it.untilMs - now() <= FOR_MS && it.points.size >= 4 && it.points.size % 2 == 0 }
    }.getOrDefault(emptyList())

    private fun set(l: List<Block>) {
        _all.value = l
        runCatching {
            val out = file.startWrite()
            runCatching { out.write(JSONArray(l.map { b -> JSONObject().put("until", b.untilMs).put("p", JSONArray(b.points.toList())) }).toString().toByteArray()) }
                .onSuccess { file.finishWrite(out) }.onFailure { file.failWrite(out) }
        }
    }

    fun add(points: DoubleArray) = set(_all.value.filter { it.untilMs > now() } + Block(points, now() + FOR_MS))

    /** Takes the last one back. */
    fun undo() = set(_all.value.dropLast(1))
    fun clear() = set(emptyList())

    /** As closed roads, for the routing. */
    fun incidents(): List<OnlineIncident> = _all.value.filter { it.untilMs > now() }.map { OnlineIncident(it.points, CLOSED, 0.0) }

    companion object {
        const val FOR_MS = 60 * 60_000L
        private const val CLOSED = 8 // the live traffic's number for a closed road

        /** The next [metres] of [route] (lat, lon, ...) from [alongM] on, but for the first bit, which the car can no longer avoid. */
        fun ahead(route: DoubleArray, alongM: Double, metres: Double, clearM: Double = 40.0): DoubleArray {
            val from = alongM + clearM
            val to = from + metres
            val out = ArrayList<Double>()
            var at = 0.0
            for (i in 1 until route.size / 2) {
                val aLat = route[2 * i - 2]; val aLon = route[2 * i - 1]; val bLat = route[2 * i]; val bLon = route[2 * i + 1]
                val d = Engine.distanceM(aLat, aLon, bLat, bLon)
                val s = maxOf(from, at); val e = minOf(to, at + d)
                if (e > s && d > 0) {
                    fun put(x: Double) { val f = (x - at) / d; out += aLat + (bLat - aLat) * f; out += aLon + (bLon - aLon) * f }
                    if (out.isEmpty()) put(s)
                    put(e)
                }
                at += d
                if (at >= to) break
            }
            return out.toDoubleArray()
        }
    }
}
