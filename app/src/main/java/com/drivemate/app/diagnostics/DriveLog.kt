package com.drivemate.app.diagnostics

import com.drivemate.app.data.METRES_PER_MILE
import com.drivemate.app.map.Tidying
import com.drivemate.app.routing.DriveController
import org.json.JSONObject
import java.io.File
import java.io.Writer

/**
 * What the app did during a drive, once a second, so that a fault can be looked at again afterwards ([ReplayScreen]). Off unless the
 * driver turns recording on; on this phone only; the last ten drives, for two weeks. Only the fields below are written: no keys, no saved
 * places, no names of people.
 */
class DriveLog(private val dir: File,
    /** Only the last [seconds] are kept, in memory and not in a file, until [keep] is called ("That was wrong"). 0: the whole drive, in a file. */
    private val seconds: Int = 0, private val nowMs: () -> Long = System::currentTimeMillis) {
    private val ring = ArrayDeque<String>()
    private inner class Ring : Writer() {
        override fun write(b: CharArray, off: Int, len: Int) {
            val line = String(b, off, len).trim()
            if (line.isEmpty()) return
            ring.addLast(line)
            while (ring.size > seconds) ring.removeFirst()
        }
        override fun flush() {}
        override fun close() = ring.clear()
    }

    /** Puts the last minutes in a file, with [words] for what was wrong as the last thing that happened. False: there is nothing yet. */
    @Synchronized
    fun keep(words: String): Boolean {
        if (ring.isEmpty()) return false
        val last = runCatching { JSONObject(ring.last()) }.getOrNull() ?: return false
        last.put("ev", (last.optJSONArray("ev") ?: org.json.JSONArray()).put(words))
        dir.mkdirs()
        tidy(dir, nowMs())
        return runCatching { File(dir, "$PREFIX${nowMs()}$ENDING").writeText((ring.dropLast(1) + last.toString()).joinToString("\n", postfix = "\n")) }.isSuccess
    }

    /** A moment of a drive. [events]: what happened in that second, in words. */
    data class Moment(
        val t: Double, val lat: Double, val lon: Double, val shownLat: Double, val shownLon: Double, val accuracyM: Double, val mph: Int, val limitMph: Int,
        val onRoute: Boolean, val noSignal: Boolean, val alongM: Double, val remainingM: Double, val remainingS: Double, val delayS: Double,
        val toTurnM: Double, val lanes: Int, val fps: Double, val slowestMs: Double, val heat: Int, val battery: Int, val events: List<String>,
        val tidied: Int = 0, val heldUpMs: Int = 0, val madeKb: Int = 0, val answerMs: Double = 0.0,
    )

    /** What the phone itself is doing. [memory]: its tidying so far; the log has what was new in each second. */
    data class Phone(
        val fps: Double, val slowestMs: Double, val heat: Int, val battery: Int, val answerMs: Double = 0.0, val memory: Tidying.Count? = null,
        /** What the map's camera is doing. */ val camera: String = "",
    )

    private var out: Writer? = null
    private var startMs = 0L
    private var lastS = -1L
    private val events = ArrayList<String>()
    private var was: DriveController.Ui? = null
    private var memoryWas: Tidying.Count? = null

    /** Whether it is writing. */
    val on @Synchronized get() = out != null

    fun start() {
        stop()
        if (seconds == 0) {
            dir.mkdirs()
            tidy(dir, nowMs())
        }
        startMs = nowMs()
        lastS = -1
        was = null
        memoryWas = null
        events.clear()
        out = if (seconds > 0) Ring() else File(dir, "$PREFIX$startMs$ENDING").bufferedWriter()
    }

    /** Something that happened: a line said, a button pressed. */
    @Synchronized
    fun event(words: String) {
        if (out != null && events.size < 20) events += words.take(200)
    }

    @Synchronized
    fun put(ui: DriveController.Ui, lat: Double, lon: Double, accuracyM: Double, phone: Phone) {
        val w = out ?: return
        val s = ui.state ?: return
        val old = was
        if (s.rerouted) event("New route" + if (old?.state?.offRoute == true) ": off the route" else "")
        if (ui.gpsLost != (old?.gpsLost ?: false)) event(if (ui.gpsLost) "GPS lost" else "GPS back")
        if (s.offRoute && old?.state?.offRoute != true) event("Off the route")
        if (s.arrived && old?.state?.arrived != true) event("Arrived")
        if ((ui.trafficDelayS == null) != (old?.trafficDelayS == null)) event(if (ui.trafficDelayS == null) "Live traffic gone" else "Live traffic known")
        was = ui
        val second = (nowMs() - startMs) / 1000
        if (second == lastS) return // the events wait for the next one
        lastS = second
        val o = JSONObject()
        fun num(k: String, v: Double, places: Int) { if (v.isFinite()) o.put(k, "%.${places}f".format(java.util.Locale.ROOT, v).toDouble()) }
        num("t", (nowMs() - startMs) / 1000.0, 1)
        num("lat", lat, 6); num("lon", lon, 6); num("sla", s.snappedLat, 6); num("slo", s.snappedLon, 6); num("acc", accuracyM, 0)
        o.put("mph", ui.speedMph).put("lim", s.speedLimitMph).put("on", s.onRoute && !s.offRoute).put("dark", ui.gpsLost)
        num("al", s.alongM, 0); num("rm", s.remainingM, 0); num("rs", s.remainingS, 0); num("del", ui.trafficDelayS ?: Double.NaN, 0); num("turn", s.toStepM, 0)
        o.put("lanes", s.laneStage).put("gps", ui.track.name)
        if (phone.camera.isNotEmpty()) o.put("cam", phone.camera)
        num("fps", phone.fps, 0); num("slow", phone.slowestMs, 0)
        num("ans", phone.answerMs, 0)
        o.put("heat", phone.heat).put("bat", phone.battery)
        val m = phone.memory
        val mw = memoryWas
        if (m != null && mw != null) {
            if (m.runs > mw.runs) o.put("gc", m.runs - mw.runs).put("gcms", m.heldUpMs - mw.heldUpMs)
            o.put("kb", (m.madeBytes - mw.madeBytes) / 1024)
        }
        memoryWas = m
        if (events.isNotEmpty()) o.put("ev", org.json.JSONArray(events))
        events.clear()
        runCatching { w.write(o.toString()); w.write("\n"); if (second % 10 == 0L) w.flush() }.onFailure { stop() } // a full phone: the drive goes on, the log does not
    }

    @Synchronized
    fun stop() {
        runCatching { out?.close() }
        out = null
    }

    companion object {
        private const val PREFIX = "log-"
        private const val ENDING = ".jsonl"
        private const val KEEP = 10
        private const val KEEP_MS = 14 * 86_400_000L

        /** The drives there are, the newest first. */
        fun all(dir: File): List<File> = dir.listFiles { f -> f.name.startsWith(PREFIX) && f.name.endsWith(ENDING) }?.sortedByDescending(::startedMs).orEmpty()

        fun startedMs(f: File): Long = f.name.removePrefix(PREFIX).removeSuffix(ENDING).toLongOrNull() ?: f.lastModified()

        fun tidy(dir: File, nowMs: Long) = all(dir).forEachIndexed { i, f -> if (i >= KEEP - 1 || nowMs - startedMs(f) > KEEP_MS) f.delete() }

        /** Lines that are cut off or damaged are left out: the app may have died in the middle of one. */
        fun read(f: File): List<Moment> = f.useLines { lines ->
            lines.mapNotNull { l ->
                runCatching {
                    val o = JSONObject(l)
                    val ev = o.optJSONArray("ev")
                    Moment(
                        o.getDouble("t"), o.getDouble("lat"), o.getDouble("lon"), o.optDouble("sla", o.getDouble("lat")), o.optDouble("slo", o.getDouble("lon")),
                        o.optDouble("acc"), o.optInt("mph"), o.optInt("lim"), o.optBoolean("on"), o.optBoolean("dark"), o.optDouble("al"), o.optDouble("rm"),
                        o.optDouble("rs"), o.optDouble("del"), o.optDouble("turn"), o.optInt("lanes"), o.optDouble("fps"), o.optDouble("slow"), o.optInt("heat"),
                        o.optInt("bat", -1), (0 until (ev?.length() ?: 0)).map { ev!!.getString(it) },
                        o.optInt("gc"), o.optInt("gcms"), o.optInt("kb"), o.optDouble("ans", 0.0),
                    )
                }.getOrNull()
            }.toList()
        }

        /** How a drive went, in one line. */
        fun summary(m: List<Moment>): String {
            if (m.isEmpty()) return "Nothing recorded"
            val dark = m.zipWithNext().sumOf { (a, b) -> if (a.noSignal) b.t - a.t else 0.0 }
            val routes = m.sumOf { x -> x.events.count { it.startsWith("New route") } }
            val far = m.last().alongM.let { if (it.isNaN()) 0.0 else it } / METRES_PER_MILE
            return "${(m.last().t / 60).toInt()} min" + (if (routes == 0 && far > 0.1) " · %.1f miles".format(far) else "") +
                " · $routes new route${if (routes == 1) "" else "s"}" + (if (dark >= 1) " · no GPS for ${dark.toInt()} s" else "") + (m.maxOf { it.heat }.let { if (it >= 2) " · phone got hot" else "" })
        }
    }
}
