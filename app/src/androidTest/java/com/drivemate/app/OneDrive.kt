package com.drivemate.app

import android.app.Activity
import android.content.Intent
import android.graphics.Bitmap
import android.location.Criteria
import android.location.Location
import android.location.LocationManager
import android.location.provider.ProviderProperties
import android.opengl.GLSurfaceView
import android.os.Debug
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.view.MotionEvent
import android.view.PixelCopy
import android.view.View
import android.view.ViewGroup
import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.lab.Screen
import com.drivemate.app.map.FrameStats
import com.drivemate.app.online.Online
import com.drivemate.app.online.TomTom
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import org.junit.FixMethodOrder
import org.junit.Test
import org.junit.runners.MethodSorters
import java.io.File
import java.util.Random
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sqrt

/**
 * ONE short drive with the real app, a pretend GPS and a pretend traffic service, and everything about it written down (lab/README.md).
 * It judges nothing. a: once, before the starts are timed. b: what needs no driving, a method for each category. c: the drive, until the
 * app is killed on the way. d: opened again, the rest of the drive, and what is left afterwards.
 */
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
class OneDrive {
    private val inst = InstrumentationRegistry.getInstrumentation()
    private val app = inst.targetContext.applicationContext as DriveMateApp
    private val main = Handler(Looper.getMainLooper())
    /** Things go wrong on purpose on the drive, unless it is the last one of all ("-e faults no"). */
    private val faults = InstrumentationRegistry.getArguments().getString("faults") != "no"
    private val out = File(app.filesDir, "lab").apply { mkdirs() }
    private fun ns() = SystemClock.elapsedRealtimeNanos()
    private fun since(t: Long) = (ns() - t) / 1e6

    private fun put(kind: String, vararg f: Pair<String, Any?>) {
        val o = JSONObject().put("kind", kind).put("t", SystemClock.elapsedRealtime())
        for ((k, v) in f) o.put(k, when (v) { is DoubleArray -> JSONArray(v.toList()); is List<*> -> JSONArray(v); is Double -> if (v.isFinite()) v else JSONObject.NULL; else -> v ?: JSONObject.NULL })
        synchronized(LOCK) { File(out, "log.jsonl").appendText("$o\n") }
    }
    private fun ms(name: String, v: Double) = put("ms", "name" to name, "ms" to v)
    /** One part that fails is written down, and the next goes on. */
    private fun part(name: String, f: () -> Unit) = try { f() } catch (e: Throwable) { put("error", "part" to name, "what" to e.stackTraceToString().take(1500)) }

    private fun <T> onMain(f: () -> T): T {
        var r: Result<T>? = null
        inst.runOnMainSync { r = runCatching(f) }
        return r!!.getOrThrow()
    }
    private fun wait(ms: Long, f: () -> Boolean): Boolean {
        val end = SystemClock.elapsedRealtime() + ms
        while (SystemClock.elapsedRealtime() < end) { if (f()) return true; Thread.sleep(20) }
        return f()
    }
    private fun shell(c: String) = inst.uiAutomation.executeShellCommand(c).use { fd -> java.io.FileInputStream(fd.fileDescriptor).use { it.readBytes().decodeToString() } }

    // ---- the screen
    private lateinit var act: MainActivity
    private fun open(): Long {
        val t = ns()
        act = inst.startActivitySync(Intent(app, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) as MainActivity
        return t
    }
    private fun sees(text: String, whole: Boolean = true) = onMain { Screen.find(act, text, whole) != null }

    /** Presses what has [label]; ms from the finger leaving the glass to the end of the app's first picture where [want] holds. Below 0: it never did. */
    private fun press(label: String, limit: Long = 5_000, whole: Boolean = true, want: (Activity) -> Boolean): Double {
        check(wait(limit) { sees(label, whole) }) { "No \"$label\" on the screen: ${onMain { Screen.texts(act) }.take(40)}" }
        val done = CountDownLatch(1)
        var took = -1.0
        main.post {
            val b = Screen.find(act, label, whole)!!.boundsInWindow
            val x = b.center.x; val y = b.center.y
            val down = SystemClock.uptimeMillis()
            fun touch(what: Int) = MotionEvent.obtain(down, SystemClock.uptimeMillis(), what, x, y, 0).let { act.dispatchTouchEvent(it); it.recycle() }
            touch(MotionEvent.ACTION_DOWN)
            main.postDelayed({
                val t = ns()
                touch(MotionEvent.ACTION_UP)
                Screen.eachFrame { val ok = want(act); if (ok) { took = since(t); done.countDown() }; ok || since(t) > limit }
            }, 40)
        }
        done.await(limit + 1_000, TimeUnit.MILLISECONDS)
        return took
    }

    private fun gl(): GLSurfaceView? { fun f(v: View): GLSurfaceView? = when (v) { is GLSurfaceView -> v; is ViewGroup -> (0 until v.childCount).firstNotNullOfOrNull { f(v.getChildAt(it)) }; else -> null }; return f(act.window.decorView) }
    private val lastFrame = FrameStats::class.java.getDeclaredField("last").apply { isAccessible = true }

    /** ms from [change] to the end of the first picture of the map that was begun after it, handed to the screen. */
    private fun drawn(change: () -> Unit): Double {
        val g = onMain { gl() } ?: error("No map on the screen")
        val t = ns()
        val before = System.nanoTime()
        change()
        g.requestRender()
        val end = ns() + 5_000_000_000L
        while (lastFrame.getLong(FrameStats) <= before) { if (ns() > end) return -1.0; Thread.sleep(0, 200_000) }
        val done = CountDownLatch(1)
        var at = -1.0
        g.queueEvent { at = since(t); done.countDown() } // runs when that picture is done
        done.await(5, TimeUnit.SECONDS)
        return at
    }

    private val copier by lazy { HandlerThread("copy").apply { start() }.let { Handler(it.looper) } }
    private fun picture(w: Int = 90, h: Int = 200): IntArray? {
        val g = onMain { gl() } ?: return null
        val b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val done = CountDownLatch(1)
        var ok = false
        runCatching { PixelCopy.request(g, b, { ok = it == PixelCopy.SUCCESS; done.countDown() }, copier) }.onFailure { return null }
        if (!done.await(3, TimeUnit.SECONDS) || !ok) return null
        return IntArray(w * h).also { b.getPixels(it, 0, w, 0, 0, w, h) }
    }

    // ---- the pretend GPS
    private val lm = app.getSystemService(LocationManager::class.java)
    private fun gpsOn() {
        runCatching { lm.removeTestProvider("gps") }
        lm.addTestProvider("gps", ProviderProperties.Builder().setHasSpeedSupport(true).setHasBearingSupport(true).setHasAltitudeSupport(true).setAccuracy(Criteria.ACCURACY_FINE).setPowerUsage(Criteria.POWER_HIGH).build())
        lm.setTestProviderEnabled("gps", true)
    }
    private fun give(lat: Double, lon: Double, speed: Double, course: Double, acc: Float = 5f) {
        lm.setTestProviderLocation("gps", Location("gps").apply {
            latitude = lat; longitude = lon; altitude = 40.0; accuracy = acc; this.speed = speed.toFloat(); bearing = ((course % 360 + 360) % 360).toFloat()
            time = System.currentTimeMillis(); elapsedRealtimeNanos = ns()
            speedAccuracyMetersPerSecond = 0.3f; bearingAccuracyDegrees = 3f; verticalAccuracyMeters = 8f
        })
    }

    // ---- the pretend traffic service, in TomTom's own format, on this phone
    private object Service {
        @Volatile var down = false
        @Volatile var closure: DoubleArray? = null
        val closureTold = AtomicLong(0)
        val answered = AtomicLong(0)
        val refused = AtomicLong(0)
        var port = 0
        fun start() {
            val s = java.net.ServerSocket(0, 50, java.net.InetAddress.getByName("127.0.0.1")); port = s.localPort
            Thread { while (true) { val c = s.accept(); Thread { runCatching { c.use(::serve) } }.start() } }.apply { isDaemon = true }.start()
        }
        private fun serve(c: java.net.Socket) {
            if (down) { refused.set(SystemClock.elapsedRealtimeNanos()); return } // no answer at all, as without a signal
            val i = c.getInputStream().buffered()
            fun line(): String { val b = StringBuilder(); while (true) { val x = i.read(); if (x < 0 || x == 10) break; if (x != 13) b.append(x.toChar()) }; return b.toString() }
            val first = line(); var n = 0
            while (true) { val h = line(); if (h.isEmpty()) break; if (h.startsWith("Content-Length:", true)) n = h.substringAfter(':').trim().toInt() }
            val body = ByteArray(n).also { var k = 0; while (k < n) { val r = i.read(it, k, n - k); if (r < 0) break; k += r } }.decodeToString()
            val shut = closure
            val answer = when {
                "incidentDetails" in first -> JSONObject().put("incidents", JSONArray().apply { shut?.let { p -> put(JSONObject().put("type", "Feature").put("geometry", JSONObject().put("type", "LineString").put("coordinates", JSONArray(p.toList().chunked(2).map { JSONArray(listOf(it[1], it[0])) })))
                    .put("properties", JSONObject().put("iconCategory", 8).put("delay", 0))) } })
                "calculateRoute" in first && "traffic=true" in first -> {
                    val pts = JSONObject(body).getJSONArray("supportingPoints")
                    JSONObject().put("routes", JSONArray().put(JSONObject().put("summary", JSONObject().put("travelTimeInSeconds", 900).put("trafficDelayInSeconds", 60).put("noTrafficTravelTimeInSeconds", 800))
                        .put("legs", JSONArray().put(JSONObject().put("points", pts))).put("sections", JSONArray().put(JSONObject().put("sectionType", "TRAFFIC").put("startPointIndex", 0).put("endPointIndex", minOf(3, pts.length() - 1)).put("magnitudeOfDelay", 2).put("effectiveSpeedInKmh", 12).put("delayInSeconds", 60).put("simpleCategory", "JAM")))))
                }
                else -> null
            }
            val b = (answer?.toString() ?: "{}").toByteArray()
            c.getOutputStream().apply { write("HTTP/1.1 ${if (answer == null) "404 Not Found" else "200 OK"}\r\nContent-Type: application/json\r\nContent-Length: ${b.size}\r\nConnection: close\r\n\r\n".toByteArray()); write(b); flush() }
            if (answer != null) { answered.set(SystemClock.elapsedRealtimeNanos()); if (shut != null && "incidentDetails" in first) closureTold.compareAndSet(0, SystemClock.elapsedRealtimeNanos()) }
        }
    }
    private fun serviceOn() {
        Service.start()
        Online::class.java.getDeclaredField("tomtom").apply { isAccessible = true }.set(app.online, { k: String -> TomTom(k, "http://127.0.0.1:${Service.port}") })
    }

    // ---- geometry
    private fun metres(a: Double, b: Double, c: Double, d: Double) = 111_320 * hypot(c - a, (d - b) * cos(Math.toRadians(a)))
    private fun course(a: Double, b: Double, c: Double, d: Double) = (Math.toDegrees(kotlin.math.atan2((d - b) * cos(Math.toRadians(a)), c - a)) + 360) % 360
    private fun turn(a: Double, b: Double) = abs((a - b + 540) % 360 - 180)

    /** The true car on a line, as a careful driver drives it: never over 28 mph, slow round corners. */
    private inner class Way(val p: DoubleArray) {
        val n = p.size / 2
        val at = DoubleArray(n)
        val v = DoubleArray(n)
        init {
            for (i in 1 until n) at[i] = at[i - 1] + metres(p[2 * i - 2], p[2 * i - 1], p[2 * i], p[2 * i + 1])
            fun dir(m: Double) = spot(m).let { a -> spot(m + 12).let { b -> course(a[0], a[1], b[0], b[1]) } }
            for (i in 0 until n) { val k = if (at[i] < 14 || at[i] > at[n - 1] - 14) 0.0 else turn(dir(at[i] - 14), dir(at[i] + 2)); v[i] = when { k > 60 -> 5.0; k > 30 -> 7.0; k > 15 -> 9.5; else -> TOP } }
            v[n - 1] = 1.5
            for (i in n - 2 downTo 0) v[i] = minOf(v[i], sqrt(v[i + 1] * v[i + 1] + 2 * 1.6 * (at[i + 1] - at[i])))
        }
        fun spot(m: Double): DoubleArray {
            val x = m.coerceIn(0.0, at[n - 1])
            var i = at.binarySearch(x).let { if (it < 0) -it - 1 else it }.coerceIn(1, n - 1)
            while (i < n - 1 && at[i] - at[i - 1] < 0.05) i++
            val f = if (at[i] > at[i - 1]) (x - at[i - 1]) / (at[i] - at[i - 1]) else 1.0
            return doubleArrayOf(p[2 * i - 2] + (p[2 * i] - p[2 * i - 2]) * f, p[2 * i - 1] + (p[2 * i + 1] - p[2 * i - 1]) * f, course(p[2 * i - 2], p[2 * i - 1], p[2 * i], p[2 * i + 1]))
        }
        fun speedAt(m: Double): Double { var i = at.binarySearch(m).let { if (it < 0) -it - 1 else it }.coerceIn(0, n - 1); if (i > 0 && m < at[i]) i--; return minOf(v[i], if (i + 1 < n) sqrt(v[i + 1] * v[i + 1] + 2 * 1.6 * maxOf(0.0, at[i + 1] - m)) else v[i]) }
        /** How far off it a place is, and how far along that is, looked for from [from] on. */
        fun off(lat: Double, lon: Double, from: Double = 0.0, to: Double = 1e12): Pair<Double, Double> {
            var best = 1e12 to 0.0
            val kx = 111_320 * cos(Math.toRadians(lat))
            for (i in 1 until n) {
                if (at[i] < from || at[i - 1] > to) continue
                val ax = (p[2 * i - 1] - lon) * kx; val ay = (p[2 * i - 2] - lat) * 111_320; val dx = (p[2 * i + 1] - lon) * kx - ax; val dy = (p[2 * i] - lat) * 111_320 - ay
                val l = dx * dx + dy * dy
                val f = if (l > 0) (-(ax * dx + ay * dy) / l).coerceIn(0.0, 1.0) else 0.0
                val d = hypot(ax + f * dx, ay + f * dy)
                if (d < best.first) best = d to at[i - 1] + f * (at[i] - at[i - 1])
            }
            return best
        }
        fun cut(from: Double, to: Double): DoubleArray = (listOf(spot(from)) + (0 until n).filter { at[it] > from && at[it] < to }.map { doubleArrayOf(p[2 * it], p[2 * it + 1]) } + listOf(spot(to))).flatMap { listOf(it[0], it[1]) }.toDoubleArray()
    }

    private fun steps(l: List<Navigation.Step>) = JSONArray(l.map { s -> JSONObject().put("type", s.type.ordinal).put("at", s.atM).put("leave", s.leaveAtM).put("turn", s.turnDeg).put("exit", s.roundaboutExit).put("text", s.text).put("arrows", JSONArray(s.laneArrows)).put("use", JSONArray(s.laneUse)) })
    private fun memory(where: String) { val i = Debug.MemoryInfo(); Debug.getMemoryInfo(i); put("memory", "where" to where, "mb" to i.totalPss / 1024.0, "native" to Debug.getNativeHeapAllocatedSize() / 1e6) }
    private val core get() = RoutingCore.open(app.routing.core.coreFile.path)
    private fun routing(): Pair<RoutingCore, WayDetails> = app.routing.javaClass.getDeclaredMethod("openRouting").apply { isAccessible = true }.invoke(app.routing).let { @Suppress("UNCHECKED_CAST") (it as Pair<RoutingCore, WayDetails>) }

    // ================================================================== a
    @Test fun a_ready() {
        File(out, "log.jsonl").delete()
        app.settings.update { it.copy(setupDone = true, theme = ThemeChoice.Night, recordDrives = false) }
        gpsOn(); app.startGpsIfAllowed()
        repeat(4) { give(FROM[0], FROM[1], 0.0, 0.0); Thread.sleep(1000) }
        open()
        put("installed", "core" to app.routing.core.installed(), "search" to app.routing.searchData.installed(), "maps" to app.mapPacks.installedFiles().map { it.name })
        Thread.sleep(3000)
    }

    // ================================================================== b: no driving. One method for each category, so that one can be run alone.
    /** The app open on Home, standing still, with a GPS that says so. */
    private fun standing(f: () -> Unit) {
        gpsOn(); app.startGpsIfAllowed()
        val beat = Thread { while (!Thread.interrupted()) { give(FROM[0], FROM[1], 0.0, 0.0); try { Thread.sleep(1000) } catch (_: InterruptedException) { break } } }.apply { start() }
        try {
            open()
            check(wait(20_000) { sees("Where to?") }) { "Home never got ready" }
            Thread.sleep(3000)
            f()
            memory("still")
        } finally { beat.interrupt(); beat.join() }
    }

    /** Category 7. */
    @Test fun b_opening() = standing {
        part("buttons") {
            repeat(30) {
                ms("open_settings", press("Settings") { Screen.find(it, "Where to?") == null && Screen.find(it, "Back") != null }); Thread.sleep(300)
                ms("button", press("Back") { Screen.find(it, "Where to?") != null }); Thread.sleep(400)
                ms("open_search", press("Search for a place") { a -> Screen.find(a, "Back") != null && Screen.find(a, "Search for a place") == null }); Thread.sleep(400)
                ms("button", press("Back") { Screen.find(it, "Where to?") != null }); Thread.sleep(400)
            }
        }
        part("voice") {
            listen()
            for (i in 1..30) { app.voice.say("In $i hundred yards, turn left onto the High Street", always = true); Thread.sleep(6_000) }
        }
    }

    /** Category 8. */
    @Test fun b_map() = standing {
        part("first drawing") {
            repeat(20) {
                press("Settings") { Screen.find(it, "Where to?") == null }; Thread.sleep(400)
                val t = ns()
                press("Back") { Screen.find(it, "Where to?") != null }
                var seen = -1.0
                while (since(t) < 5000) { val x = picture(); if (x != null && x.toSet().size > 60) { seen = since(t); break } }
                ms("first_cached", seen - 40); Thread.sleep(600)
            }
        }
        part("decode") {
            val (c, w) = routing()
            val native = Planner::class.java.declaredMethods.first { it.name == "nativePoints" }.apply { isAccessible = true }
            for (q in LOCAL + REGIONAL + NATIONAL + LONG) Planner.plan(c, w, q[0], q[1], q[2], q[3], Double.NaN, 0).use { p ->
                val h = Planner::class.java.getDeclaredField("handle").apply { isAccessible = true }.getLong(p)
                val s = ns(); native.invoke(if (java.lang.reflect.Modifier.isStatic(native.modifiers)) null else Planner.Companion, h, 0); ms("decode", since(s))
            }
        }
        part("map, nobody driving") { mapTimes() }
    }

    /** Category 8 too: the map under a moving car, a minute and a half, with no directions. By itself: the GPS of [standing] would pull it back. */
    @Test fun b_moving() {
        gpsOn(); app.startGpsIfAllowed()
        give(FROM[0], FROM[1], 0.0, 0.0); open()
        check(wait(20_000) { sees("Where to?") }) { "Home never got ready" }
        val (c, w) = routing()
        val p = Planner.plan(c, w, FROM[0], FROM[1], TO[0], TO[1], Double.NaN, 0).use { it.options[0].points }
        onMain { app.feed.setRoute(p) }
        way = Way(p); told = way; truth = way.spot(0.0)
        for (s in 0 until 90) {
            val t = ns()
            tick()
            if (s % 5 == 0) put("frames", "fps" to FrameStats.fps, "worst" to FrameStats.worstMs, "answer" to FrameStats.answerMs)
            if (s in 30..50) while (since(t) < 850) { val q = ns(); picture()?.let { x -> put("picture", "colours" to x.toSet().size, "route" to x.count { k -> routeLike(k) }, "ms" to since(q)) } }
            Thread.sleep(maxOf(0L, 1000 - since(t).toLong()))
        }
        onMain { app.feed.setRoute(null) }
    }

    /** Category 9, the part with nobody driving. */
    @Test fun b_faults() = standing {
        part("no way there") {
            val (c, w) = routing()
            for (q in listOf(doubleArrayOf(49.96, -7.5), doubleArrayOf(55.0, 0.5), doubleArrayOf(53.8, -4.3))) { // the open sea
                val t = ns()
                val said = runCatching { Planner.plan(c, w, FROM[0], FROM[1], q[0], q[1], Double.NaN, 0).use { "${it.options[0].metres}" } }.exceptionOrNull()?.message
                put("fallback", "where" to "plan", "ms" to since(t), "said" to said)
            }
        }
        part("leaks") {
            fun count() = doubleArrayOf(Thread.getAllStackTraces().size.toDouble(), File("/proc/self/fd").list()!!.size.toDouble(), Debug.getNativeHeapAllocatedSize() / 1e6, (Runtime.getRuntime().let { it.totalMemory() - it.freeMemory() }) / 1e6)
            fun round() { onMain { app.routing.showPreview(SavedPlace("Chadwick Street", "Swinton", TO[0], TO[1]), FROM[0], FROM[1], null, 0) }; wait(5000) { app.routing.preview.value?.plan != null }; onMain { app.routing.closePreview() }
                press("Settings") { Screen.find(it, "Back") != null }; Thread.sleep(200); press("Back") { Screen.find(it, "Where to?") != null }; Thread.sleep(200) }
            fun settle() { repeat(3) { System.gc(); System.runFinalization(); Thread.sleep(500) } }
            repeat(5) { round() }; settle(); val a = count()
            repeat(15) { round() }; settle(); val b = count()
            repeat(15) { round() }; settle(); val c = count()
            put("leaks", "after5" to a, "after20" to b, "after35" to c)
        }
        part("damage") {
            val trip = File(app.filesDir, "trip.json")
            trip.writeText("{\"v\":2,\"to\":{\"na"); put("damage", "what" to "a half-written trip", "ok" to (app.trips.left() == null)); app.trips.forget()
            val bad = File(app.cacheDir, "half.dmcore"); app.routing.core.coreFile.inputStream().use { i -> bad.outputStream().use { o -> o.write(i.readNBytes(3_000_000)) } }
            put("damage", "what" to "half a road file is refused", "ok" to (runCatching { RoutingCore.open(bad.path) }.exceptionOrNull() is java.io.IOException)); bad.delete()
            val s = File(app.cacheDir, "half.dmsearch"); app.routing.searchData.file.inputStream().use { i -> s.outputStream().use { o -> o.write(i.readNBytes(900_000)) } }
            put("damage", "what" to "half a search file is refused", "ok" to (runCatching { com.drivemate.app.engine.Search().add(s.path) }.exceptionOrNull() is java.io.IOException)); s.delete()
            val m = File(app.cacheDir, "half.pmtiles"); m.writeBytes(ByteArray(4000) { 7 }); put("damage", "what" to "a broken map is refused", "ok" to !com.drivemate.app.map.MapPacks.opens(m)); m.delete()
            val t = com.drivemate.app.routing.TripKeeper.Trip(SavedPlace("x", "", 1.0, 2.0), emptyList(), 0, 1, System.currentTimeMillis(), 1.0, 2.0)
            val stop = java.util.concurrent.atomic.AtomicBoolean(); val w = Thread { while (!stop.get()) app.trips.save(t) }.apply { start() }
            var torn = 0; repeat(300) { if (app.trips.left() == null) torn++ }; stop.set(true); w.join(); app.trips.forget()
            put("damage", "what" to "read while it is being written, 300 times", "ok" to (torn <= 1), "torn" to torn)
        }
        memory("still")
        beat.interrupt()
    }

    private fun mapTimes() {
        val m = app.phoneMap
        val (c, w) = routing()
        val plan = Planner.plan(c, w, FROM[0], FROM[1], TO[0], TO[1], Double.NaN, 0)
        val way = plan.options[0].points; plan.close()
        m.setBrowse(false); Thread.sleep(500)
        repeat(12) { i ->
            ms("route", drawn { m.setRoute(if (i % 2 == 0) way else way.copyOf(way.size / 4 * 2)) }); Thread.sleep(80)
            ms("marker", drawn { m.setMarkers(doubleArrayOf(0.0, 200.0 + 50 * i, 1.0, 900.0)) }); Thread.sleep(80)
            ms("pan", drawn { m.gesture(500f, 1000f, 30f, 20f, 1f) }); Thread.sleep(80)
            ms("zoom", drawn { m.gesture(500f, 1000f, 0f, 0f, if (i % 2 == 0) 1.15f else 0.87f) }); Thread.sleep(80)
        }
        val owner = com.drivemate.app.map.MapEngine::class.java.getDeclaredField("owner").apply { isAccessible = true }
        repeat(6) { i ->
            val want = if (i % 2 == 0) ThemeChoice.Day else ThemeChoice.Night
            val r = owner.get(m)!!; val f = r.javaClass.getDeclaredField("lastLook").apply { isAccessible = true }; val was = f.get(r)
            val t = ns(); app.settings.update { it.copy(theme = want) }
            while (f.get(r) === was && since(t) < 5000) Thread.sleep(1)
            ms("style", if (f.get(r) === was) -1.0 else since(t) + drawn { }.coerceAtMost(40.0)); Thread.sleep(700)
        }
        // From following the car to the whole route: until a place on the map stands still.
        repeat(4) { i ->
            val t = ns()
            onMain { if (i % 2 == 0) m.showRoutes(listOf(way), 0.14f, 0.4f) else m.follow() }
            var last = FloatArray(2); var still = -1L; var end = -1.0
            while (since(t) < 6000) {
                val p = m.screenAt(doubleArrayOf(way[0], way[1]))
                val moved = p == null || last.isEmpty() || hypot((p[0] - last[0]).toDouble(), (p[1] - last[1]).toDouble()) > 1.5
                if (moved) { still = -1 } else if (still < 0) { still = ns(); end = since(t) } else if (since(still) > 350) break
                if (p != null) last = p; Thread.sleep(20)
            }
            ms("camera", end); Thread.sleep(500)
        }
        onMain { m.setRoute(null); m.setMarkers(DoubleArray(0)); m.recentre() }
    }

    // ================================================================== c and d: the drive
    private lateinit var d: DriveController
    private lateinit var way: Way       // what the car drives
    private lateinit var told: Way      // what the app wants it to drive
    @Volatile private var m = 0.0       // how far along [way]
    @Volatile private var fixAt = 0L
    @Volatile private var truth = DoubleArray(3)
    private var odo = 0.0
    private val fresh = AtomicLong(0)
    @Volatile private var hide = false
    @Volatile private var wild = false
    @Volatile private var following = true
    private var apartAt = 0L
    private val rng = Random(11)
    private var ex = 0.0
    private var ey = 0.0

    /** One second of driving: the car moves on, and the GPS says where about it is. */
    private fun tick(dt: Double = 1.0) {
        var left = dt
        var v = way.speedAt(m)
        while (left > 0) { v = way.speedAt(m); m = minOf(m + v * minOf(0.1, left), way.at.last()); odo += v * minOf(0.1, left); left -= 0.1 }
        if (m >= way.at.last() - 0.5) v = 0.0
        val p = way.spot(m); truth = p
        ex = 0.93 * ex + 0.368 * 3.0 * rng.nextGaussian(); ey = 0.93 * ey + 0.368 * 3.0 * rng.nextGaussian()
        if (!following && apartAt == 0L && told.off(p[0], p[1]).first > 20) { apartAt = ns(); put("apart") }
        put("truth", "lat" to p[0], "lon" to p[1], "course" to p[2], "v" to v, "odo" to odo, "hidden" to hide, "following" to following, "off" to told.off(p[0], p[1]).first)
        if (hide) return
        val jump = if (wild) 0.0036 else 0.0
        fixAt = ns(); fresh.set(fixAt)
        give(p[0] + ey / 111_320 + jump, p[1] + ex / (111_320 * cos(Math.toRadians(p[0]))), maxOf(0.0, v + 0.2 * rng.nextGaussian()), p[2] + (if (v > 1) 2.0 * rng.nextGaussian() else 0.0))
    }

    private val seenRoute = java.util.concurrent.atomic.AtomicReference(DoubleArray(0))
    private fun take(why: String, u: DriveController.Ui) {
        val pts = d.routePoints()
        if (pts.contentEquals(seenRoute.getAndSet(pts))) return
        put("route", "why" to why, "points" to pts, "steps" to steps(u.steps))
        told = Way(pts)
        // From here on the driver does what the app says, from where the car truly is.
        val (off, at) = told.off(truth[0], truth[1], 0.0, 400.0)
        if (off < 60) { way = told; m = at; following = true }
    }

    private fun watch(): Job {
        var was: DriveController.Ui? = null
        // What the GPS says is known when the app's own state changes: timed on a thread of its own, so as not to wait for the screen.
        return CoroutineScope(Dispatchers.Default).launch {
            d.ui.collect { u ->
                val s = u.state ?: return@collect
                val now = ns()
                val fix = if (s !== was?.state) fresh.getAndSet(0) else 0L
                if (s !== was?.state) put("ui", "ms" to if (fix > 0) (now - fix) / 1e6 else Double.NaN, "along" to s.alongM, "left" to s.remainingS, "leftM" to s.remainingM, "off" to s.offRoute, "on" to s.onRoute, "re" to s.rerouted, "lost" to u.gpsLost, "track" to u.track.name,
                    "lat" to s.snappedLat, "lon" to s.snappedLon, "arrived" to s.arrived, "step" to s.stepIndex, "toStep" to s.toStepM, "say" to s.say, "cues" to s.cues.map { it.step }, "mph" to s.speedLimitMph, "speed" to u.speedMph, "head" to u.headingDeg, "trouble" to s.trouble, "closed" to s.roadClosed)
                if (s.rerouted && was?.state?.rerouted != true) main.post { Screen.eachFrame { val ok = Screen.find(act, "Finding a new route…") == null; if (ok) ms("guidance_shown", since(now)); ok } }
                if (u.faster != null && was?.faster == null) put("offer", "closed" to u.faster!!.closed, "sinceTold" to if (Service.closureTold.get() > 0) (now - Service.closureTold.get()) / 1e6 else -1.0)
                if (u.trafficDelayS != null && was?.trafficDelayS == null) put("traffic shown")
                if (s.rerouted || !d.routePoints().contentEquals(seenRoute.get())) take(if (s.rerouted) "reroute" else "change", u)
                was = u
            }
        }
    }
    private fun listen() {
        val asked = java.util.concurrent.ConcurrentHashMap<String, Long>()
        app.voice.asked = { l -> asked[l] = ns(); put("asked", "line" to l, "odo" to odo) }
        app.voice.fate = { l, w -> put("voice", "line" to l, "fate" to w.name, "ms" to (asked[l]?.let { since(it) } ?: -1.0)) }
    }

    @Test fun c_drive() {
        serviceOn()
        app.settings.update { it.copy(tomtomKey = "lab", theme = ThemeChoice.Night, voice = true) }
        gpsOn(); app.startGpsIfAllowed()
        repeat(4) { give(FROM[0], FROM[1], 0.0, 0.0); Thread.sleep(1000) }
        val beat = Thread { while (!Thread.interrupted()) { give(FROM[0], FROM[1], 0.0, 0.0); try { Thread.sleep(1000) } catch (_: InterruptedException) { break } } }.apply { start() }
        open()
        check(wait(20_000) { sees("Where to?") })
        // As a driver does it: the search, the place, GO. (Typed through the app's own text field.)
        part("by hand") {
            press("Search for a place") { Screen.find(it, "Search for a place") == null }; Thread.sleep(700)
            shell("input text Chadwick%sStreet%sSwinton")
            check(wait(15_000) { sees("Chadwick Street", false) && onMain { Screen.texts(act).count { it.startsWith("Chadwick Street") } } > 1 }) { "${onMain { Screen.texts(act) }}" }
            put("found", "texts" to onMain { Screen.texts(act) }.take(20))
        }
        // The very place, so that it is the same drive each time.
        onMain { act.opened.value = com.drivemate.app.data.SavedRoute("Chadwick Street", null, emptyList(), SavedPlace("Chadwick Street", "Swinton", TO[0], TO[1])) }
        check(wait(20_000) { app.routing.preview.value?.let { it.plan != null && !it.planning } == true }) { "No plan: ${app.routing.preview.value?.error}" }
        Thread.sleep(1500)
        app.routing.preview.value!!.plan!!.options.drop(1).forEach { o -> val (c, w) = routing(); put("route", "why" to "alternative", "points" to o.points, "steps" to steps(app.routing.preview.value!!.plan!!.steps(o.index, c, w, 0))) }
        beat.interrupt()
        ms("start_drive", press("GO", 15_000) { app.routing.drive.value != null })
        check(wait(5_000) { app.routing.drive.value != null })
        d = app.routing.drive.value!!
        way = Way(d.routePoints()); told = way; truth = way.spot(0.0); seenRoute.set(d.routePoints())
        put("route", "why" to "plan", "points" to d.routePoints(), "steps" to steps(d.ui.value.steps), "metres" to way.at.last())
        Thread.sleep(300); listen()
        val job = watch()
        val events = HandlerThread("events").apply { start() }.let { Handler(it.looper) }
        val done = mutableSetOf<String>()
        fun once(name: String, due: Boolean, f: () -> Unit) { if (due && (faults || name in ALWAYS) && done.add(name)) { put("event", "name" to name, "odo" to odo); events.post { part(name, f) } } }
        var next = SystemClock.elapsedRealtime()
        var downSince = 0L
        for (s in 0 until 2400) {
            next += 1000; Thread.sleep(maxOf(0, next - SystemClock.elapsedRealtime()))
            tick()
            val run = odo
            if (s % 5 == 0) put("frames", "fps" to FrameStats.fps, "worst" to FrameStats.worstMs, "answer" to FrameStats.answerMs)
            if (s % 15 == 0) memory("driving")
            // A wild fix, 400 m off, once.
            wild = faults && s == 40
            once("whole route", run > 500) {
                ms("overview", press("More") { Screen.find(it, "Overview") != null }.let { press("Overview") { Screen.find(it, "Recentre") != null || Screen.find(it, "Overview") == null } }); Thread.sleep(2500)
                if (sees("Recentre")) ms("button", press("Recentre") { Screen.find(it, "More") != null })
            }
            once("flicker", run > 900) { for (i in 0 until 40) { val t = ns(); picture()?.let { x -> put("picture", "colours" to x.toSet().size, "route" to x.count { c -> routeLike(c) }, "ms" to since(t)) }; Thread.sleep(60) } }
            // The turn that is missed: the car keeps to the other side of the junction.
            if ("missed" !in done && told.spot(m).let { metres(it[0], it[1], MISS[0], MISS[1]) } < 14) {
                done += "missed"; following = false
                val (c, w) = routing()
                val away = Planner.plan(c, w, MISS[0] + 20 * cos(Math.toRadians(MISS[2])) / 111_320, MISS[1] + 20 * kotlin.math.sin(Math.toRadians(MISS[2])) / (111_320 * cos(Math.toRadians(MISS[0]))), MISS[0] + 1500 * cos(Math.toRadians(MISS[2])) / 111_320, MISS[1] + 1500 * kotlin.math.sin(Math.toRadians(MISS[2])) / (111_320 * cos(Math.toRadians(MISS[0]))), MISS[2], 0).use { it.options[0].points }
                way = Way(doubleArrayOf(truth[0], truth[1], MISS[0], MISS[1]) + away); m = 0.0
                put("event", "name" to "missed", "odo" to odo)
            }
            // Signal lost over the minute in which the app asks for news, and back.
            if (faults && !Service.down && "signal lost" !in done && s >= 165 && following) { done += "signal lost"; Service.down = true; downSince = ns(); put("event", "name" to "signal lost"); events.post { shell("cmd connectivity airplane-mode enable") } }
            if (Service.down && Service.refused.get() > downSince && s > 190 || Service.down && s > 240) {
                // The road is shut ahead: known only once there is a signal again.
                if (following && told.at.last() - m > 2500) Service.closure = told.cut(m + 1500, m + 1900)
                Service.down = false; val t = ns()
                put("event", "name" to "signal back", "closure" to Service.closure)
                events.post { shell("cmd connectivity airplane-mode disable"); val ok = wait(60_000) { Service.answered.get() > t }; put("recovered", "ms" to if (ok) (Service.answered.get() - t) / 1e6 else -1.0) }
            }
            if (d.ui.value.faster != null) once("way round taken", true) {
                Thread.sleep(600); put("offered", "texts" to onMain { Screen.texts(act) }.take(30))
                ms("button", press("Take it") { Screen.find(it, "Take it") == null })
            }
            once("voice dies", s >= 330) {
                shell("am force-stop com.google.android.tts"); Thread.sleep(300)
                val t = ns(); val line = "The voice was stopped and is back"
                val was = app.voice.fate; var spoken = -1.0
                app.voice.fate = { l, w -> was?.invoke(l, w); if (l == line && w == Voice.Fate.Started && spoken < 0) spoken = since(t) }
                app.voice.say(line, always = true); wait(12_000) { spoken >= 0 }
                put("voice back", "ms" to spoken, "screen" to onMain { Screen.texts(act) }.take(12))
                if (spoken < 0) { val t2 = ns(); val line2 = "A second try"; var s2 = -1.0; app.voice.fate = { l, w -> was?.invoke(l, w); if (l == line2 && w == Voice.Fate.Started) s2 = since(t2) }; app.voice.say(line2, always = true); wait(12_000) { s2 >= 0 }; put("voice second try", "ms" to s2) }
                app.voice.fate = was
            }
            once("stop added", s >= 370) {
                val at = told.spot(minOf(m + 1200, told.at.last() - 600))
                val stop = app.routing.nearby(listOf("Petrol station", "Car park", "Fast food"), at[0], at[1]).first()
                var t = ns(); var why = runBlocking(Dispatchers.Main) { d.off { addStop(SavedPlace(stop.name, stop.area, stop.lat, stop.lon)) } }; ms("add_stop", since(t)); put("stop", "name" to stop.name, "why" to why)
                Thread.sleep(3500)
                val r = Random(5); val at2 = told.spot(minOf(m + 1500, told.at.last() - 400)); val other = app.routing.nearby(listOf("Petrol station", "Supermarket", "Pub"), at2[0], at2[1]).let { it[r.nextInt(it.size)] }
                t = ns(); why = runBlocking(Dispatchers.Main) { d.off { setStops(listOf(SavedPlace(other.name, other.area, other.lat, other.lon))) } }; ms("change_stop", since(t))
                Thread.sleep(3500)
                // A stop there is no way to: the route there is has to stay.
                val had = d.routePoints(); t = ns(); why = runBlocking(Dispatchers.Main) { d.off { setStops(listOf(SavedPlace("The sea", "", 53.8, -4.3))) } }
                put("fallback", "where" to "stop", "ms" to since(t), "said" to why, "kept" to had.contentEquals(d.routePoints()))
                t = ns(); runBlocking(Dispatchers.Main) { d.off { setStops(emptyList()) } }; ms("remove_stop", since(t))
            }
            if (faults && s in 410..429) { if (!hide) put("event", "name" to "gps lost"); hide = true } else { if (hide) put("event", "name" to "gps back"); hide = false }
            if (s >= 450 && told.at.last() - m < 1900 || told.at.last() - m < 900) break
        }
        put("event", "name" to "killed", "odo" to odo, "lat" to truth[0], "lon" to truth[1])
        File(out, "where.txt").writeText("${truth[0]},${truth[1]},${truth[2]},$odo")
        job.cancel()
        Process.killProcess(Process.myPid())
    }

    @Test fun d_again() {
        val (lat, lon, dir, before) = File(out, "where.txt").readText().split(',').map { it.toDouble() }
        odo = before; truth = doubleArrayOf(lat, lon, dir)
        serviceOn(); gpsOn(); app.startGpsIfAllowed()
        val beat = Thread { while (!Thread.interrupted()) { give(lat, lon, 8.0, dir); try { Thread.sleep(1000) } catch (_: InterruptedException) { break } } }.apply { start() }
        val born = Process.getStartElapsedRealtime()
        val t = open()
        val shown = wait(30_000) { app.routing.drive.value?.ui?.value?.state != null && onMain { Screen.find(act, "More") != null && Screen.find(act, "Finding your position…") == null } }
        put("restored", "ok" to shown, "ms" to since(t), "sinceBorn" to SystemClock.elapsedRealtime() - born, "texts" to onMain { Screen.texts(act) }.take(20))
        beat.interrupt()
        check(shown) { "The drive did not come back" }
        d = app.routing.drive.value!!
        told = Way(d.routePoints()); seenRoute.set(d.routePoints()); way = told; m = told.off(lat, lon, 0.0, 500.0).second
        put("route", "why" to "restored", "points" to d.routePoints(), "steps" to steps(d.ui.value.steps))
        listen()
        val job = watch()
        // Away from the app and back, on the way.
        part("home and back") { shell("input keyevent HOME"); Thread.sleep(1500); val r = ns(); app.startActivity(Intent(app, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); wait(5000) { app.onScreen.value && onMain { act.hasWindowFocus() && Screen.find(act, "More") != null } }; ms("restore_state", since(r)) }
        var next = SystemClock.elapsedRealtime(); var still = 0
        for (s in 0 until 600) {
            next += 1000; Thread.sleep(maxOf(0, next - SystemClock.elapsedRealtime())); tick()
            if (s % 5 == 0) put("frames", "fps" to FrameStats.fps, "worst" to FrameStats.worstMs, "answer" to FrameStats.answerMs)
            if (s % 15 == 0) memory("driving")
            if (d.ui.value.state?.arrived == true) break
            if (m >= way.at.last() - 0.5 && ++still > 40) break
        }
        Thread.sleep(2500)
        put("end", "arrived" to (d.ui.value.state?.arrived == true), "offM" to metres(truth[0], truth[1], TO[0], TO[1]), "odo" to odo, "texts" to onMain { Screen.texts(act) }.take(20))
        job.cancel()
        onMain { app.endDrive() }
        Thread.sleep(1500)
        put("afterwards", "trip forgotten" to (app.trips.left() == null), "drive gone" to (app.routing.drive.value == null))
        app.settings.update { it.copy(tomtomKey = "") }
        memory("after")
    }

    /** The colour of the route's line on the night map, or near it. */
    private fun routeLike(c: Int): Boolean { val r = c shr 16 and 255; val g = c shr 8 and 255; val b = c and 255; return b > 170 && g > 110 && b - r > 70 }

    private companion object {
        val LOCK = Any()
        val ALWAYS = setOf("whole route", "flicker")
        const val TOP = 12.3 // 27.5 mph
        // Salford Quays to Swinton, 5 miles: a roundabout with a road through the middle of it, lights, the A6, mini-roundabouts.
        val FROM = doubleArrayOf(53.4690, -2.2870)
        val TO = doubleArrayOf(53.5130, -2.3390)
        /** The junction where the car goes the wrong way, and which way that is. */
        val MISS = doubleArrayOf(53.48586, -2.27684, 259.0)
        private fun q(vararg v: Double) = doubleArrayOf(*v)
        val LOCAL = listOf(q(53.469, -2.287, 53.513, -2.339), q(51.209, -2.647, 51.1475, -2.714), q(52.4862, -1.8904, 52.45, -1.93), q(51.5074, -0.1278, 51.54, -0.1), q(55.953, -3.188, 55.93, -3.25), q(51.4816, -3.1791, 51.51, -3.23), q(53.8008, -1.5491, 53.83, -1.6), q(54.5973, -5.9301, 54.62, -5.87))
        val REGIONAL = listOf(q(53.469, -2.287, 53.8008, -1.5491), q(51.4545, -2.5879, 51.0543, -3.1), q(52.4862, -1.8904, 52.9548, -1.1581), q(51.5074, -0.1278, 52.2053, 0.1218), q(55.953, -3.188, 55.8642, -4.2518), q(50.8225, -0.1372, 50.9097, -1.4044))
        val NATIONAL = listOf(q(53.469, -2.287, 51.5074, -0.1278), q(51.4545, -2.5879, 53.8008, -1.5491), q(52.4862, -1.8904, 54.9783, -1.6178), q(51.4816, -3.1791, 52.6309, 1.2974), q(55.953, -3.188, 53.469, -2.287), q(50.3755, -4.1427, 51.5074, -0.1278))
        val LONG = listOf(q(50.0664, -5.7148, 58.6373, -3.0689), q(50.0664, -5.7148, 57.1497, -2.0943), q(51.1279, 1.3134, 57.4778, -4.2247), q(50.3755, -4.1427, 55.8642, -4.2518), q(51.5074, -0.1278, 57.4778, -4.2247), q(52.6309, 1.2974, 56.4907, -4.2026))
    }
}
    }

    /** The times of categories 1 to 6 once more, in the real app, with the last drive. */
    @Test fun b_times() = standing {
        part("plans") {
            val (c, w) = routing()
            val native = Planner::class.java.declaredMethods.firstOrNull { it.name == "nativePoints" }?.apply { isAccessible = true }
            fun plans(name: String, pairs: List<DoubleArray>) = pairs.forEach { q ->
                val t = ns()
                val p = Planner.plan(c, w, q[0], q[1], q[2], q[3], Double.NaN, 0, com.drivemate.app.engine.TripConditions.now(1.0))
                val took = since(t)
                ms(name, took)
                if (p.options.size > 1) ms("alternatives", took)
                put("plan", "name" to name, "km" to p.options[0].metres / 1000, "ways" to p.options.size)
                val h = Planner::class.java.getDeclaredField("handle").apply { isAccessible = true }.getLong(p)
                native?.let { m -> val s = ns(); m.invoke(if (java.lang.reflect.Modifier.isStatic(m.modifiers)) null else Planner.Companion, h, 0); ms("decode", since(s)) }
                p.close()
            }
            plans("plan_local", LOCAL); plans("plan_regional", REGIONAL); plans("plan_national", NATIONAL); plans("plan_long", LONG)
            plans("plan_local", LOCAL); plans("plan_regional", REGIONAL); plans("plan_national", NATIONAL); plans("plan_long", LONG)
            for (s in listOf(53.4875 to -2.2901, 53.4961 to -2.3012, 53.5010 to -2.3100)) repeat(3) {
                val t = ns(); Planner.plan(c, w, FROM[0], FROM[1], TO[0], TO[1], Double.NaN, 0, stops = doubleArrayOf(s.first, s.second)).close(); ms("add_stop_plan", since(t))
            }
        }
        part("search") {
            fun near(a: Double, b: Double, c: Double, d: Double) = metres(a, b, c, d) / 1000
            for (line in File(app.filesDir, "lab/queries.tsv").readLines()) {
                val (kind, q, near, name, where) = line.split('\t')
                val (nlat, nlon) = near.split(',').map { it.toDouble() }
                val (lat, lon) = where.split(',').map { it.toDouble() }
                val t = ns()
                val r = app.routing.search(q, nlat, nlon)
                val took = since(t)
                val a = ns(); app.routing.search(q, nlat, nlon)
                val again = since(a)
                val rank = r.indexOfFirst { near(it.lat, it.lon, lat, lon) < 3 && (kind == "postcode" || name.lowercase() in it.name.lowercase()) }
                put("search", "how" to kind, "q" to q, "ms" to took, "again" to again, "rank" to rank + 1, "n" to r.size)
            }
            for (i in 0 until 40) {
                val lat = 50.9 + i * 0.09; val lon = -1.6 - (i % 7) * 0.13
                var t = ns(); app.routing.roadAt(lat, lon, Double.NaN); app.routing.placeName(lat, lon); ms("reverse", since(t))
                t = ns(); app.routing.nearby(listOf("Petrol station"), lat, lon); ms("nearby", since(t))
            }
            for (i in 0 until 10) { val t = ns(); val r = app.routing.search("Chadwick Street Swinton", FROM[0], FROM[1]).first(); val (c, w) = routing(); Planner.plan(c, w, FROM[0], FROM[1], r.lat, r.lon, Double.NaN, 0).close(); ms("search_to_route", since(t)) }
        }
        part("gps filter") {
            val f = GpsFilter(); val r = Random(3); var lat = FROM[0]
            for (i in 0 until 400) { lat += 12.0 / 111_320; val wild = i % 25 == 24; val t = ns()
                val e = f.update(1000.0 + i, lat + (if (wild) 0.004 else r.nextGaussian() * 2e-5), FROM[1], 5.0, 12.0, 0.0); ms("filter", since(t))
                if (wild) put("wild", "off" to metres(e.lat, e.lon, lat, FROM[1])) }
            f.close()
        }
    }

    private fun mapTimes() {
        val m = app.phoneMap
        val (c, w) = routing()
        val plan = Planner.plan(c, w, FROM[0], FROM[1], TO[0], TO[1], Double.NaN, 0)
        val way = plan.options[0].points; plan.close()
        m.setBrowse(false); Thread.sleep(500)
        repeat(12) { i ->
            ms("route", drawn { m.setRoute(if (i % 2 == 0) way else way.copyOf(way.size / 4 * 2)) }); Thread.sleep(80)
            ms("marker", drawn { m.setMarkers(doubleArrayOf(0.0, 200.0 + 50 * i, 1.0, 900.0)) }); Thread.sleep(80)
            ms("pan", drawn { m.gesture(500f, 1000f, 30f, 20f, 1f) }); Thread.sleep(80)
            ms("zoom", drawn { m.gesture(500f, 1000f, 0f, 0f, if (i % 2 == 0) 1.15f else 0.87f) }); Thread.sleep(80)
        }
        val owner = com.drivemate.app.map.MapEngine::class.java.getDeclaredField("owner").apply { isAccessible = true }
        repeat(6) { i ->
            val want = if (i % 2 == 0) ThemeChoice.Day else ThemeChoice.Night
            val r = owner.get(m)!!; val f = r.javaClass.getDeclaredField("lastLook").apply { isAccessible = true }; val was = f.get(r)
            val t = ns(); app.settings.update { it.copy(theme = want) }
            while (f.get(r) === was && since(t) < 5000) Thread.sleep(1)
            ms("style", if (f.get(r) === was) -1.0 else since(t) + drawn { }.coerceAtMost(40.0)); Thread.sleep(700)
        }
        // From following the car to the whole route: until a place on the map stands still.
        repeat(4) { i ->
            val t = ns()
            onMain { if (i % 2 == 0) m.showRoutes(listOf(way), 0.14f, 0.4f) else m.follow() }
            var last = FloatArray(2); var still = -1L; var end = -1.0
            while (since(t) < 6000) {
                val p = m.screenAt(doubleArrayOf(way[0], way[1]))
                val moved = p == null || last.isEmpty() || hypot((p[0] - last[0]).toDouble(), (p[1] - last[1]).toDouble()) > 1.5
                if (moved) { still = -1 } else if (still < 0) { still = ns(); end = since(t) } else if (since(still) > 350) break
                if (p != null) last = p; Thread.sleep(20)
            }
            ms("camera", end); Thread.sleep(500)
        }
        onMain { m.setRoute(null); m.setMarkers(DoubleArray(0)); m.recentre() }
    }

    // ================================================================== c and d: the drive
    private lateinit var d: DriveController
    private lateinit var way: Way       // what the car drives
    private lateinit var told: Way      // what the app wants it to drive
    @Volatile private var m = 0.0       // how far along [way]
    @Volatile private var fixAt = 0L
    @Volatile private var truth = DoubleArray(3)
    private var odo = 0.0
    private val fresh = AtomicLong(0)
    @Volatile private var hide = false
    @Volatile private var wild = false
    @Volatile private var following = true
    private var apartAt = 0L
    private val rng = Random(11)
    private var ex = 0.0
    private var ey = 0.0

    /** One second of driving: the car moves on, and the GPS says where about it is. */
    private fun tick(dt: Double = 1.0) {
        var left = dt
        var v = way.speedAt(m)
        while (left > 0) { v = way.speedAt(m); m = minOf(m + v * minOf(0.1, left), way.at.last()); odo += v * minOf(0.1, left); left -= 0.1 }
        if (m >= way.at.last() - 0.5) v = 0.0
        val p = way.spot(m); truth = p
        ex = 0.93 * ex + 0.368 * 3.0 * rng.nextGaussian(); ey = 0.93 * ey + 0.368 * 3.0 * rng.nextGaussian()
        if (!following && apartAt == 0L && told.off(p[0], p[1]).first > 20) { apartAt = ns(); put("apart") }
        put("truth", "lat" to p[0], "lon" to p[1], "course" to p[2], "v" to v, "odo" to odo, "hidden" to hide, "following" to following, "off" to told.off(p[0], p[1]).first)
        if (hide) return
        val jump = if (wild) 0.0036 else 0.0
        fixAt = ns(); fresh.set(fixAt)
        give(p[0] + ey / 111_320 + jump, p[1] + ex / (111_320 * cos(Math.toRadians(p[0]))), maxOf(0.0, v + 0.2 * rng.nextGaussian()), p[2] + (if (v > 1) 2.0 * rng.nextGaussian() else 0.0))
    }

    private val seenRoute = java.util.concurrent.atomic.AtomicReference(DoubleArray(0))
    private fun take(why: String, u: DriveController.Ui) {
        val pts = d.routePoints()
        if (pts.contentEquals(seenRoute.getAndSet(pts))) return
        put("route", "why" to why, "points" to pts, "steps" to steps(u.steps))
        told = Way(pts)
        // From here on the driver does what the app says, from where the car truly is.
        val (off, at) = told.off(truth[0], truth[1], 0.0, 400.0)
        if (off < 60) { way = told; m = at; following = true }
    }

    private fun watch(): Job {
        var was: DriveController.Ui? = null
        // What the GPS says is known when the app's own state changes: timed on a thread of its own, so as not to wait for the screen.
        return CoroutineScope(Dispatchers.Default).launch {
            d.ui.collect { u ->
                val s = u.state ?: return@collect
                val now = ns()
                val fix = if (s !== was?.state) fresh.getAndSet(0) else 0L
                if (s !== was?.state) put("ui", "ms" to if (fix > 0) (now - fix) / 1e6 else Double.NaN, "along" to s.alongM, "left" to s.remainingS, "leftM" to s.remainingM, "off" to s.offRoute, "on" to s.onRoute, "re" to s.rerouted, "lost" to u.gpsLost, "track" to u.track.name,
                    "lat" to s.snappedLat, "lon" to s.snappedLon, "arrived" to s.arrived, "step" to s.stepIndex, "toStep" to s.toStepM, "say" to s.say, "cues" to s.cues.map { it.step }, "mph" to s.speedLimitMph, "speed" to u.speedMph, "head" to u.headingDeg, "trouble" to s.trouble, "closed" to s.roadClosed)
                if (s.rerouted && was?.state?.rerouted != true) main.post { Screen.eachFrame { val ok = Screen.find(act, "Finding a new route…") == null; if (ok) ms("guidance_shown", since(now)); ok } }
                if (u.faster != null && was?.faster == null) put("offer", "closed" to u.faster!!.closed, "sinceTold" to if (Service.closureTold.get() > 0) (now - Service.closureTold.get()) / 1e6 else -1.0)
                if (u.trafficDelayS != null && was?.trafficDelayS == null) put("traffic shown")
                if (s.rerouted || !d.routePoints().contentEquals(seenRoute.get())) take(if (s.rerouted) "reroute" else "change", u)
                was = u
            }
        }
    }
    private fun listen() {
        val asked = java.util.concurrent.ConcurrentHashMap<String, Long>()
        app.voice.asked = { l -> asked[l] = ns(); put("asked", "line" to l, "odo" to odo) }
        app.voice.fate = { l, w -> put("voice", "line" to l, "fate" to w.name, "ms" to (asked[l]?.let { since(it) } ?: -1.0)) }
    }

    @Test fun c_drive() {
        serviceOn()
        app.settings.update { it.copy(tomtomKey = "lab", theme = ThemeChoice.Night, voice = true) }
        gpsOn(); app.startGpsIfAllowed()
        repeat(4) { give(FROM[0], FROM[1], 0.0, 0.0); Thread.sleep(1000) }
        val beat = Thread { while (!Thread.interrupted()) { give(FROM[0], FROM[1], 0.0, 0.0); try { Thread.sleep(1000) } catch (_: InterruptedException) { break } } }.apply { start() }
        open()
        check(wait(20_000) { sees("Where to?") })
        // As a driver does it: the search, the place, GO. (Typed through the app's own text field.)
        part("by hand") {
            press("Search for a place") { Screen.find(it, "Search for a place") == null }; Thread.sleep(700)
            shell("input text Chadwick%sStreet%sSwinton")
            check(wait(15_000) { sees("Chadwick Street", false) && onMain { Screen.texts(act).count { it.startsWith("Chadwick Street") } } > 1 }) { "${onMain { Screen.texts(act) }}" }
            put("found", "texts" to onMain { Screen.texts(act) }.take(20))
        }
        // The very place, so that it is the same drive each time.
        onMain { act.opened.value = com.drivemate.app.data.SavedRoute("Chadwick Street", null, emptyList(), SavedPlace("Chadwick Street", "Swinton", TO[0], TO[1])) }
        check(wait(20_000) { app.routing.preview.value?.let { it.plan != null && !it.planning } == true }) { "No plan: ${app.routing.preview.value?.error}" }
        Thread.sleep(1500)
        app.routing.preview.value!!.plan!!.options.drop(1).forEach { o -> val (c, w) = routing(); put("route", "why" to "alternative", "points" to o.points, "steps" to steps(app.routing.preview.value!!.plan!!.steps(o.index, c, w, 0))) }
        beat.interrupt()
        ms("start_drive", press("GO", 15_000) { app.routing.drive.value != null })
        check(wait(5_000) { app.routing.drive.value != null })
        d = app.routing.drive.value!!
        way = Way(d.routePoints()); told = way; truth = way.spot(0.0); seenRoute.set(d.routePoints())
        put("route", "why" to "plan", "points" to d.routePoints(), "steps" to steps(d.ui.value.steps), "metres" to way.at.last())
        Thread.sleep(300); listen()
        val job = watch()
        val events = HandlerThread("events").apply { start() }.let { Handler(it.looper) }
        val done = mutableSetOf<String>()
        fun once(name: String, due: Boolean, f: () -> Unit) { if (due && (faults || name in ALWAYS) && done.add(name)) { put("event", "name" to name, "odo" to odo); events.post { part(name, f) } } }
        var next = SystemClock.elapsedRealtime()
        var downSince = 0L
        for (s in 0 until 2400) {
            next += 1000; Thread.sleep(maxOf(0, next - SystemClock.elapsedRealtime()))
            tick()
            val run = odo
            if (s % 5 == 0) put("frames", "fps" to FrameStats.fps, "worst" to FrameStats.worstMs, "answer" to FrameStats.answerMs)
            if (s % 15 == 0) memory("driving")
            // A wild fix, 400 m off, once.
            wild = faults && s == 40
            once("whole route", run > 500) {
                ms("overview", press("More") { Screen.find(it, "Overview") != null }.let { press("Overview") { Screen.find(it, "Recentre") != null || Screen.find(it, "Overview") == null } }); Thread.sleep(2500)
                if (sees("Recentre")) ms("button", press("Recentre") { Screen.find(it, "More") != null })
            }
            once("flicker", run > 900) { for (i in 0 until 40) { val t = ns(); picture()?.let { x -> put("picture", "colours" to x.toSet().size, "route" to x.count { c -> routeLike(c) }, "ms" to since(t)) }; Thread.sleep(60) } }
            // The turn that is missed: the car keeps to the other side of the junction.
            if ("missed" !in done && told.spot(m).let { metres(it[0], it[1], MISS[0], MISS[1]) } < 14) {
                done += "missed"; following = false
                val (c, w) = routing()
                val away = Planner.plan(c, w, MISS[0] + 20 * cos(Math.toRadians(MISS[2])) / 111_320, MISS[1] + 20 * kotlin.math.sin(Math.toRadians(MISS[2])) / (111_320 * cos(Math.toRadians(MISS[0]))), MISS[0] + 1500 * cos(Math.toRadians(MISS[2])) / 111_320, MISS[1] + 1500 * kotlin.math.sin(Math.toRadians(MISS[2])) / (111_320 * cos(Math.toRadians(MISS[0]))), MISS[2], 0).use { it.options[0].points }
                way = Way(doubleArrayOf(truth[0], truth[1], MISS[0], MISS[1]) + away); m = 0.0
                put("event", "name" to "missed", "odo" to odo)
            }
            // Signal lost over the minute in which the app asks for news, and back.
            if (faults && !Service.down && "signal lost" !in done && s >= 165 && following) { done += "signal lost"; Service.down = true; downSince = ns(); put("event", "name" to "signal lost"); events.post { shell("cmd connectivity airplane-mode enable") } }
            if (Service.down && Service.refused.get() > downSince && s > 190 || Service.down && s > 240) {
                // The road is shut ahead: known only once there is a signal again.
                if (following && told.at.last() - m > 2500) Service.closure = told.cut(m + 1500, m + 1900)
                Service.down = false; val t = ns()
                put("event", "name" to "signal back", "closure" to Service.closure)
                events.post { shell("cmd connectivity airplane-mode disable"); val ok = wait(60_000) { Service.answered.get() > t }; put("recovered", "ms" to if (ok) (Service.answered.get() - t) / 1e6 else -1.0) }
            }
            if (d.ui.value.faster != null) once("way round taken", true) {
                Thread.sleep(600); put("offered", "texts" to onMain { Screen.texts(act) }.take(30))
                ms("button", press("Take it") { Screen.find(it, "Take it") == null })
            }
            once("voice dies", s >= 330) {
                shell("am force-stop com.google.android.tts"); Thread.sleep(300)
                val t = ns(); val line = "The voice was stopped and is back"
                val was = app.voice.fate; var spoken = -1.0
                app.voice.fate = { l, w -> was?.invoke(l, w); if (l == line && w == Voice.Fate.Started && spoken < 0) spoken = since(t) }
                app.voice.say(line, always = true); wait(12_000) { spoken >= 0 }
                put("voice back", "ms" to spoken, "screen" to onMain { Screen.texts(act) }.take(12))
                if (spoken < 0) { val t2 = ns(); val line2 = "A second try"; var s2 = -1.0; app.voice.fate = { l, w -> was?.invoke(l, w); if (l == line2 && w == Voice.Fate.Started) s2 = since(t2) }; app.voice.say(line2, always = true); wait(12_000) { s2 >= 0 }; put("voice second try", "ms" to s2) }
                app.voice.fate = was
            }
            once("stop added", s >= 370) {
                val at = told.spot(minOf(m + 1200, told.at.last() - 600))
                val stop = app.routing.nearby(listOf("Petrol station", "Car park", "Fast food"), at[0], at[1]).first()
                var t = ns(); var why = runBlocking(Dispatchers.Main) { d.off { addStop(SavedPlace(stop.name, stop.area, stop.lat, stop.lon)) } }; ms("add_stop", since(t)); put("stop", "name" to stop.name, "why" to why)
                Thread.sleep(3500)
                val r = Random(5); val at2 = told.spot(minOf(m + 1500, told.at.last() - 400)); val other = app.routing.nearby(listOf("Petrol station", "Supermarket", "Pub"), at2[0], at2[1]).let { it[r.nextInt(it.size)] }
                t = ns(); why = runBlocking(Dispatchers.Main) { d.off { setStops(listOf(SavedPlace(other.name, other.area, other.lat, other.lon))) } }; ms("change_stop", since(t))
                Thread.sleep(3500)
                // A stop there is no way to: the route there is has to stay.
                val had = d.routePoints(); t = ns(); why = runBlocking(Dispatchers.Main) { d.off { setStops(listOf(SavedPlace("The sea", "", 53.8, -4.3))) } }
                put("fallback", "where" to "stop", "ms" to since(t), "said" to why, "kept" to had.contentEquals(d.routePoints()))
                t = ns(); runBlocking(Dispatchers.Main) { d.off { setStops(emptyList()) } }; ms("remove_stop", since(t))
            }
            if (faults && s in 410..429) { if (!hide) put("event", "name" to "gps lost"); hide = true } else { if (hide) put("event", "name" to "gps back"); hide = false }
            if (s >= 450 && told.at.last() - m < 1900 || told.at.last() - m < 900) break
        }
        put("event", "name" to "killed", "odo" to odo, "lat" to truth[0], "lon" to truth[1])
        File(out, "where.txt").writeText("${truth[0]},${truth[1]},${truth[2]},$odo")
        job.cancel()
        Process.killProcess(Process.myPid())
    }

    @Test fun d_again() {
        val (lat, lon, dir, before) = File(out, "where.txt").readText().split(',').map { it.toDouble() }
        odo = before; truth = doubleArrayOf(lat, lon, dir)
        serviceOn(); gpsOn(); app.startGpsIfAllowed()
        val beat = Thread { while (!Thread.interrupted()) { give(lat, lon, 8.0, dir); try { Thread.sleep(1000) } catch (_: InterruptedException) { break } } }.apply { start() }
        val born = Process.getStartElapsedRealtime()
        val t = open()
        val shown = wait(30_000) { app.routing.drive.value?.ui?.value?.state != null && onMain { Screen.find(act, "More") != null && Screen.find(act, "Finding your position…") == null } }
        put("restored", "ok" to shown, "ms" to since(t), "sinceBorn" to SystemClock.elapsedRealtime() - born, "texts" to onMain { Screen.texts(act) }.take(20))
        beat.interrupt()
        check(shown) { "The drive did not come back" }
        d = app.routing.drive.value!!
        told = Way(d.routePoints()); seenRoute.set(d.routePoints()); way = told; m = told.off(lat, lon, 0.0, 500.0).second
        put("route", "why" to "restored", "points" to d.routePoints(), "steps" to steps(d.ui.value.steps))
        listen()
        val job = watch()
        // Away from the app and back, on the way.
        part("home and back") { shell("input keyevent HOME"); Thread.sleep(1500); val r = ns(); app.startActivity(Intent(app, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); wait(5000) { app.onScreen.value && onMain { act.hasWindowFocus() && Screen.find(act, "More") != null } }; ms("restore_state", since(r)) }
        var next = SystemClock.elapsedRealtime(); var still = 0
        for (s in 0 until 600) {
            next += 1000; Thread.sleep(maxOf(0, next - SystemClock.elapsedRealtime())); tick()
            if (s % 5 == 0) put("frames", "fps" to FrameStats.fps, "worst" to FrameStats.worstMs, "answer" to FrameStats.answerMs)
            if (s % 15 == 0) memory("driving")
            if (d.ui.value.state?.arrived == true) break
            if (m >= way.at.last() - 0.5 && ++still > 40) break
        }
        Thread.sleep(2500)
        put("end", "arrived" to (d.ui.value.state?.arrived == true), "offM" to metres(truth[0], truth[1], TO[0], TO[1]), "odo" to odo, "texts" to onMain { Screen.texts(act) }.take(20))
        job.cancel()
        onMain { app.endDrive() }
        Thread.sleep(1500)
        put("afterwards", "trip forgotten" to (app.trips.left() == null), "drive gone" to (app.routing.drive.value == null))
        app.settings.update { it.copy(tomtomKey = "") }
        memory("after")
    }

    /** The colour of the route's line on the night map, or near it. */
    private fun routeLike(c: Int): Boolean { val r = c shr 16 and 255; val g = c shr 8 and 255; val b = c and 255; return b > 170 && g > 110 && b - r > 70 }

    private companion object {
        val LOCK = Any()
        val ALWAYS = setOf("whole route", "flicker")
        const val TOP = 12.3 // 27.5 mph
        // Salford Quays to Swinton, 5 miles: a roundabout with a road through the middle of it, lights, the A6, mini-roundabouts.
        val FROM = doubleArrayOf(53.4690, -2.2870)
        val TO = doubleArrayOf(53.5130, -2.3390)
        /** The junction where the car goes the wrong way, and which way that is. */
        val MISS = doubleArrayOf(53.48586, -2.27684, 259.0)
        private fun q(vararg v: Double) = doubleArrayOf(*v)
        val LOCAL = listOf(q(53.469, -2.287, 53.513, -2.339), q(51.209, -2.647, 51.1475, -2.714), q(52.4862, -1.8904, 52.45, -1.93), q(51.5074, -0.1278, 51.54, -0.1), q(55.953, -3.188, 55.93, -3.25), q(51.4816, -3.1791, 51.51, -3.23), q(53.8008, -1.5491, 53.83, -1.6), q(54.5973, -5.9301, 54.62, -5.87))
        val REGIONAL = listOf(q(53.469, -2.287, 53.8008, -1.5491), q(51.4545, -2.5879, 51.0543, -3.1), q(52.4862, -1.8904, 52.9548, -1.1581), q(51.5074, -0.1278, 52.2053, 0.1218), q(55.953, -3.188, 55.8642, -4.2518), q(50.8225, -0.1372, 50.9097, -1.4044))
        val NATIONAL = listOf(q(53.469, -2.287, 51.5074, -0.1278), q(51.4545, -2.5879, 53.8008, -1.5491), q(52.4862, -1.8904, 54.9783, -1.6178), q(51.4816, -3.1791, 52.6309, 1.2974), q(55.953, -3.188, 53.469, -2.287), q(50.3755, -4.1427, 51.5074, -0.1278))
        val LONG = listOf(q(50.0664, -5.7148, 58.6373, -3.0689), q(50.0664, -5.7148, 57.1497, -2.0943), q(51.1279, 1.3134, 57.4778, -4.2247), q(50.3755, -4.1427, 55.8642, -4.2518), q(51.5074, -0.1278, 57.4778, -4.2247), q(52.6309, 1.2974, 56.4907, -4.2026))
    }
}
