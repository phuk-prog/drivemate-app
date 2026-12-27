package com.drivemate.app

import android.graphics.Bitmap
import android.graphics.Canvas
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.net.TrafficStats
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.GLES30
import android.os.Debug
import android.os.ParcelFileDescriptor
import android.os.Process
import android.os.SystemClock
import androidx.car.app.OnDoneCallback
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.testing.SessionController
import androidx.car.app.testing.TestCarContext
import androidx.car.app.testing.TestScreenManager
import androidx.lifecycle.Lifecycle
import androidx.test.core.app.ActivityScenario
import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.car.CarSession
import com.drivemate.app.car.NavScreen
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.location.GpsSource
import com.drivemate.app.map.Heat
import com.drivemate.app.map.LabelOverlay
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapRenderer
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.ui.near
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.voice.Voice
import java.io.File
import java.nio.ByteBuffer
import java.util.Locale
import kotlin.math.abs
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Test

/** Measures, on the emulator, what the 51 targets ask of a phone. It judges nothing: one line for each thing measured. Run by tools/emulator/targets.sh. */
class TargetsTest {
    private val tools = InstrumentationRegistry.getInstrumentation()
    private val app get() = tools.targetContext.applicationContext as DriveMateApp
    private val home = SavedPlace("Work Yard", "Oldham", 53.526, -2.088)

    private fun out(id: String, what: String) = File(app.filesDir, "targets.tsv").appendText("T\t$id\t${what.replace('\n', ' ')}\n")
    private fun tell(id: String, body: () -> Unit) { runCatching(body).onFailure { out(id, "DID NOT RUN: ${it.toString().take(300)}") } }
    private fun f(x: Double) = "%.1f".format(Locale.UK, x)
    private fun spread(ms: List<Double>): String { val s = ms.sorted(); return if (s.isEmpty()) "none" else "n ${s.size}, half ${f(s[s.size / 2])}, 95% ${f(s[(s.size * 95 / 100).coerceAtMost(s.size - 1)])}, 99% ${f(s[(s.size * 99 / 100).coerceAtMost(s.size - 1)])}, worst ${f(s.last())} ms" }
    private fun ms(what: () -> Unit): Double { val t = System.nanoTime(); what(); return (System.nanoTime() - t) / 1e6 }
    private fun <T> main(what: () -> T): T { var r: Result<T>? = null; tools.runOnMainSync { r = runCatching(what) }; return r!!.getOrThrow() }
    private fun sh(c: String): String = ParcelFileDescriptor.AutoCloseInputStream(tools.uiAutomation.executeShellCommand(c)).use { String(it.readBytes()) }
    private fun until(seconds: Int, step: Long = 5, ready: () -> Boolean): Boolean { val end = SystemClock.elapsedRealtime() + seconds * 1000L; while (!ready()) { if (SystemClock.elapsedRealtime() > end) return false; Thread.sleep(step) }; return true }
    private fun table(name: String) = javaClass.classLoader!!.getResourceAsStream(name)!!.bufferedReader().readLines().filter { it.isNotBlank() }.map { it.split('\t') }

    private fun oldham() {
        for (p in listOf("ACCESS_FINE_LOCATION", "ACCESS_COARSE_LOCATION", "POST_NOTIFICATIONS")) tools.uiAutomation.grantRuntimePermission(app.packageName, "android.permission.$p")
        val asset = { name: String, to: File -> to.parentFile!!.mkdirs(); tools.context.assets.open(name).use { i -> to.outputStream().use { i.copyTo(it) } } }
        val e = CoreDownloader.Edition("map-2026-12-14", "", emptyList(), "x")
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) asset(n, File(app.routing.core.folderFor(e), n))
        asset("north-west-england.pmtiles", File(app.filesDir, "maps/north-west-england.pmtiles"))
        main { app.routing.core.use(e); app.routing.reopen(); app.reloadMaps(); app.settings.update { Settings.Values(setupDone = true, home = home, theme = ThemeChoice.Day) } }
    }

    // --- A pretend GPS, once a second or as fast as it goes.
    private val gps = GpsFilter()
    private var t = 1000.0
    @Suppress("UNCHECKED_CAST")
    private val state get() = GpsSource::class.java.getDeclaredField("_state").apply { isAccessible = true }.get(app.gps) as MutableStateFlow<GpsSource.State>
    private fun place(p: DoubleArray, speed: Double = 8.0) {
        t += 1
        val e = gps.update(t, p[0], p[1], 5.0, speed, if (speed > 0) p[2] else Double.NaN)
        main { state.value = GpsSource.State(running = true, estimate = e.copy(tSeconds = SystemClock.elapsedRealtimeNanos() / 1e9), satellitesUsed = 9, satellitesSeen = 12) }
    }
    private fun seconds(pts: DoubleArray): List<DoubleArray> {
        val out = mutableListOf<DoubleArray>()
        for (i in 1 until pts.size / 2) {
            val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
            val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
            val len = Math.hypot(dx, dy)
            var at = 0.0
            while (at < len) { val k = at / len; out += doubleArrayOf(pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * k, pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * k, (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360); at += 8.0 }
        }
        return out
    }
    private fun plan(to: SavedPlace = home): Double { main { app.routing.closePreview() }; val a = System.nanoTime(); main { app.routing.showPreview(to, 53.517, -2.105, null, 0) }; check(until(30, 1) { app.routing.preview.value?.plan != null }) { "no route" }; return (System.nanoTime() - a) / 1e6 }
    private fun startDrive(): List<DoubleArray> {
        plan()
        main { check(app.routing.startDrive(app.voice, 0) { p, m, l -> app.feed.setRoute(p, m, l) } == null); app.feed.follow() }
        return seconds(app.routing.drive.value!!.routePoints())
    }
    private fun open(): ActivityScenario<MainActivity> { val s = ActivityScenario.launch(MainActivity::class.java); Thread.sleep(4000); main { app.gps.stop() }; place(doubleArrayOf(53.517, -2.105, 0.0), 0.0); return s }

    @Test fun a_search() {
        oldham()
        tell("1A.3") {
            runBlocking { app.routing.searchData.download() }
            check(app.routing.searchData.installed()) { "the search file did not download: ${app.routing.searchData.state.value}" }
            android.util.Log.i("TARGETS", "downloaded ${app.routing.searchData.file.length()}"); val first = ms { app.routing.search("ol", 53.517, -2.105) }
            val keys = mutableListOf<Double>()
            for (w in listOf("Hemel Hempstead", "Uxbridge", "High Street Bath", "Manchester Airport", "Tesco Oldham", "King Street Leeds", "Birmingham", "Rochdale Road"))
                for (n in 2..w.length) { android.util.Log.i("TARGETS", "asking ${w.take(n)}"); keys += ms { app.routing.search(w.take(n), 53.517, -2.105) } }
            out("1A.3", "offline search for each letter: ${spread(keys)}; the very first, opening the file: ${f(first)} ms")
        }
        tell("1A.6") {
            val times = mutableListOf<Double>(); var right = 0; val wrong = mutableListOf<String>(); val all = table("targets-postcodes.tsv")
            for ((code, lat, lon) in all) { var ok = false; times += ms { ok = app.routing.search(code, 53.517, -2.105).firstOrNull()?.let { near(it.lat, it.lon, lat.toDouble(), lon.toDouble()) < 500 } == true }; if (ok) right++ else wrong += code }
            out("1A.6", "$right of ${all.size} postcodes right; ${spread(times)}; not right: ${wrong.take(5)}")
        }
        tell("1A.5") {
            val times = mutableListOf<Double>(); var right = 0; val all = table("targets-houses.tsv")
            for ((q, lat, lon) in all) { var ok = false; times += ms { ok = app.routing.search(q, 53.517, -2.105).firstOrNull()?.let { near(it.lat, it.lon, lat.toDouble(), lon.toDouble()) < 500 } == true }; if (ok) right++ }
            out("1A.5", "$right of ${all.size} addresses right at the top; ${spread(times)}")
        }
    }

    @Test fun b_routes_and_no_signal() {
        oldham()
        tell("1D.1") { plan(); out("1D.1", "a short route, asked for until it is on the screen's list: ${spread((1..30).map { plan() })}") }
        tell("1D.7") {
            // A key that is no key: the app would ask online, and there is nothing to ask.
            main { app.settings.update { it.copy(tomtomKey = "not-a-key") } }
            sh("svc wifi disable"); sh("svc data disable"); Thread.sleep(4000)
            try { out("1D.7", "a route with the signal gone and online services on: ${spread((1..10).map { plan() })}") }
            finally { main { app.settings.update { it.copy(tomtomKey = "") } }; sh("svc wifi enable"); sh("svc data enable"); Thread.sleep(8000) }
        }
    }

    @Test fun c_drive_once_a_second() {
        oldham()
        val s = open()
        tell("1B.1") {
            val all = startDrive()
            val list = all.take(minOf(90, all.size - 30))
            list.take(10).forEach { place(it); Thread.sleep(1000) }
            sh("dumpsys gfxinfo ${app.packageName} reset"); sh("dumpsys SurfaceFlinger --timestats -clear -enable")
            val net = TrafficStats.getUidRxBytes(Process.myUid()) + TrafficStats.getUidTxBytes(Process.myUid())
            val cpu = Process.getElapsedCpuTime(); val began = SystemClock.elapsedRealtime()
            list.drop(10).forEach { val a = SystemClock.elapsedRealtime(); place(it); Thread.sleep(maxOf(0, 1000 - (SystemClock.elapsedRealtime() - a))) }
            val took = (SystemClock.elapsedRealtime() - began) / 1000.0
            val g = sh("dumpsys gfxinfo ${app.packageName}")
            out("1B.2", "the cards (not the map), ${f(took)} s of driving: " + g.lines().filter { l -> listOf("Total frames", "Janky frames:", "50th perc", "90th perc", "99th perc").any { it in l } }.joinToString("; ") { it.trim() })
            val stats = sh("dumpsys SurfaceFlinger --timestats -dump"); sh("dumpsys SurfaceFlinger --timestats -disable")
            var layer = ""
            for (l in stats.lines()) { if (l.startsWith("layerName")) layer = l; if ("drivemate" in layer && (l.startsWith("averageFPS") || l.startsWith("totalFrames") || l.startsWith("droppedFrames"))) out("1B.1", "$layer | $l") }
            val mem = Debug.MemoryInfo().also { Debug.getMemoryInfo(it) }
            out("1G.6", "on a drive with the 3D map: ${mem.totalPss / 1024} MB in all; graphics ${mem.getMemoryStat("summary.graphics").toLong() / 1024}, native ${mem.getMemoryStat("summary.native-heap").toLong() / 1024}, java ${mem.getMemoryStat("summary.java-heap").toLong() / 1024}, code ${mem.getMemoryStat("summary.code").toLong() / 1024} MB")
            val bytes = TrafficStats.getUidRxBytes(Process.myUid()) + TrafficStats.getUidTxBytes(Process.myUid()) - net
            out("1G.9", "$bytes bytes in ${f(took)} s with no key: ${f(bytes / took * 3600 / 1e6)} MB an hour")
            out("1G.4", "no battery here; the work done: ${f((Process.getElapsedCpuTime() - cpu) / took / 10)}% of one processor (the emulator draws with it too)")
            runCatching { val b = tools.uiAutomation.takeScreenshot()!!; File(app.filesDir, "shot.jpg").outputStream().use { o -> Bitmap.createScaledBitmap(b.copy(Bitmap.Config.ARGB_8888, false), 480, b.height * 480 / b.width, true).compress(Bitmap.CompressFormat.JPEG, 70, o) } }
        }
        main { app.routing.endDrive() }
        s.close()
    }

    @Test fun d_voice_and_music() {
        val audio = app.getSystemService(AudioManager::class.java)
        val v = app.voice
        tell("1E.3") {
            Thread.sleep(8000)
            val fates = java.util.concurrent.ConcurrentHashMap<String, Long>()
            val gains = java.util.concurrent.ConcurrentLinkedQueue<Pair<Int, Long>>()
            main { v.muted = false; v.fate = { l, w -> if (w == Voice.Fate.Started || w == Voice.Fate.Finished) fates["$l|$w"] = SystemClock.elapsedRealtime() } }
            val music = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN).setWillPauseWhenDucked(true)
                .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setOnAudioFocusChangeListener { c -> gains += c to SystemClock.elapsedRealtime() }.build()
            val start = mutableListOf<Double>(); val back = mutableListOf<Double>()
            for (k in 1..12) {
                audio.requestAudioFocus(music); gains.clear()
                val line = "In $k hundred yards, turn left onto Station Road"
                val a = SystemClock.elapsedRealtime()
                main { v.say(line) }
                if (!until(20) { fates.containsKey("$line|${Voice.Fate.Finished}") }) continue
                start += (fates["$line|${Voice.Fate.Started}"]!! - a).toDouble()
                val done = fates["$line|${Voice.Fate.Finished}"]!!
                if (until(5) { gains.any { it.first == AudioManager.AUDIOFOCUS_GAIN } }) back += (gains.first { it.first == AudioManager.AUDIOFOCUS_GAIN }.second - done).toDouble()
                Thread.sleep(700)
            }
            audio.abandonAudioFocusRequest(music)
            check(start.isNotEmpty()) { "the emulator's voice never spoke" }
            out("1E.3", "asked to the voice starting, with the 300 ms of quiet put in on purpose: ${spread(start)}; the first ${f(start.first())}")
            out("1E.5", "last word to the music being let back: ${spread(back)}")
        }
    }

    @Test fun e_heat() = tell("1B.5") {
        fun now() = "step ${Heat.level}, pictures a second near a turn ${Heat.fps(MapEngine.Pace.Busy, false)}, on a road ${Heat.fps(MapEngine.Pace.Driving, false)}"
        val s = open()
        for ((name, n) in listOf("cool" to 0, "light" to 1, "moderate" to 2, "severe" to 3)) { sh("cmd thermalservice override-status $n"); Thread.sleep(2500); out("1B.5", "told the phone's heat is $name: ${now()}") }
        sh("cmd thermalservice reset"); s.close()
    }

    @Test fun f_map_offscreen() {
        val map = File(tools.targetContext.cacheDir, "targets.pmtiles")
        tools.context.assets.open("north-west-england.pmtiles").use { i -> map.outputStream().use { i.copyTo(it) } }
        val w = 720; val h = 1280
        val dpy = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY); EGL14.eglInitialize(dpy, IntArray(2), 0, IntArray(2), 1)
        val c = arrayOfNulls<EGLConfig>(1)
        EGL14.eglChooseConfig(dpy, intArrayOf(EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_STENCIL_SIZE, 8, EGL14.EGL_RENDERABLE_TYPE, 0x40, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE), 0, c, 0, 1, IntArray(1), 0)
        val ctx = EGL14.eglCreateContext(dpy, c[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0)
        val surface = EGL14.eglCreatePbufferSurface(dpy, c[0], intArrayOf(EGL14.EGL_WIDTH, w, EGL14.EGL_HEIGHT, h, EGL14.EGL_NONE), 0)
        check(EGL14.eglMakeCurrent(dpy, surface, surface, ctx))
        val engine = MapEngine(tools.targetContext)
        try {
            engine.loadFiles(listOf(map))
            val overlay = LabelOverlay(tools.targetContext)
            val r = MapRenderer(engine, 2f, overlay); r.onSurfaceCreated(null, null); r.onSurfaceChanged(null, w, h)
            val canvas = Canvas(Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888))
            val px = ByteBuffer.allocateDirect(w * h * 4)
            fun draw() { r.onDrawFrame(null); overlay.onDraw(canvas); GLES30.glFinish() }
            fun look(): IntArray { px.rewind(); GLES30.glReadPixels(0, 0, w, h, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, px); return IntArray((w / 8) * (h / 8)) { i -> val x = (i % (w / 8)) * 8; val y = (i / (w / 8)) * 8; px.getInt((y * w + x) * 4) } }
            engine.setRoute(doubleArrayOf(53.526, -2.088, 53.517, -2.105))
            fun car(k: Int) { val q = k / 1500.0; engine.updateCar(SystemClock.elapsedRealtimeNanos() / 1e9, 53.526 - 0.009 * q, -2.088 - 0.017 * q, 10.0, 228.0, true, 1505 * q, 400.0) }
            car(0)
            tell("1B.3") {
                val a = System.nanoTime(); var n = 0
                while (look().distinct().size < 12 && n < 2000) { draw(); n++ }
                out("1B.3", "a map never seen before, asked for until it is drawn: ${f((System.nanoTime() - a) / 1e6)} ms, $n pictures (several pieces of map at once)")
            }
            tell("1B.1") {
                for (k in 0 until 200) { if (k % 10 == 0) car(k); draw(); Thread.sleep(10) }
                val each = (200 until 800).map { k -> if (k % 10 == 0) car(k); ms { draw() } }
                out("1B.1", "one picture of the map drawn flat out, 720 by 1280, by the emulator's processor instead of a graphics chip: ${spread(each)}")
            }
            tell("1B.4") {
                engine.setBrowse(true, 10.0); repeat(60) { draw(); Thread.sleep(15) }
                var was = look(); var blank = 0; var n = 0; val jumps = mutableListOf<Pair<Double, Double>>()
                var z = 10.0
                while (z <= 18.0) {
                    engine.setBrowse(true, z); repeat(3) { draw(); Thread.sleep(8) }
                    val now = look(); n++
                    if (now.distinct().size < 4) blank++
                    var d = 0.0; for (i in now.indices) for (b in 8..24 step 8) d += abs((now[i] shr b and 255) - (was[i] shr b and 255))
                    jumps += z to d / now.size / 3 / 2.55; was = now; z += 0.05
                }
                val worst = jumps.sortedByDescending { it.second }.take(4)
                out("1B.4", "zoom 10 to 18 in steps of 0.05: $blank blank pictures of $n; change from one to the next: half ${f(jumps.map { it.second }.sorted()[n / 2])}%, most ${worst.joinToString { "${f(it.second)}% at ${f(it.first)}" }}")
            }
        } finally { engine.close(); EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT); EGL14.eglDestroySurface(dpy, surface); EGL14.eglDestroyContext(dpy, ctx); map.delete() }
    }

    @Test fun g_car_screen() {
        oldham(); val s = open()
        tell("1H.4") {
            val all = startDrive()
            val car = main { TestCarContext.createCarContext(app) }; val session = main { CarSession() }
            main { SessionController(session, car, android.content.Intent()).moveToState(Lifecycle.State.RESUMED) }
            val nav = main { car.getCarService(TestScreenManager::class.java).top as NavScreen }
            val times = all.take(80).map { place(it); tools.waitForIdleSync(); var d = 0.0; main { d = ms { nav.onGetTemplate() } }; d }
            out("1H.4", "the car's screen made anew for a new place: ${spread(times)} (without the cable or Wi-Fi to the car)")
            val tpl = main { nav.onGetTemplate() as NavigationTemplate }
            val end = tpl.actionStrip!!.actions.first { it.title.toString() == "End" }
            val a = System.nanoTime(); main { end.onClickDelegate!!.sendClick(object : OnDoneCallback {}) }; until(5, 1) { app.routing.drive.value == null }
            out("1H.5", "End pressed on the car's screen, until the drive has ended: ${f((System.nanoTime() - a) / 1e6)} ms")
        }
        main { app.routing.endDrive() }; s.close()
    }

    /** Hours of driving, as fast as they go. */
    @Test fun h_long_drive() {
        oldham(); val s = open()
        tell("1G.3") {
            val minutes = InstrumentationRegistry.getArguments().getString("minutes")?.toInt() ?: 7
            fun mem(): Long { Runtime.getRuntime().gc(); Thread.sleep(1500); return Debug.getPss() / 1024 }
            val end = SystemClock.elapsedRealtime() + minutes * 60_000; var done = 0L; var laps = 0; val sizes = mutableListOf<Long>()
            while (SystemClock.elapsedRealtime() < end) {
                val all = startDrive(); all.forEach { place(it) }; done += all.size; main { app.routing.endDrive() }; laps++
                if (laps % 5 == 0 || laps == 2) { sizes += mem()
                    val m = Debug.MemoryInfo().also { Debug.getMemoryInfo(it) }
                    out("1G.3", "after $laps drives: native in use ${Debug.getNativeHeapAllocatedSize() / 1_000_000} MB, java in use ${Runtime.getRuntime().let { (it.totalMemory() - it.freeMemory()) / 1_000_000 }} MB; " + m.memoryStats.filter { it.key.startsWith("summary") }.entries.joinToString { "${it.key.removePrefix("summary.")} ${it.value.toLong() / 1024}" }) }
            }
            Thread.sleep(20_000); sizes += mem()
            out("1G.3", "$laps drives, ${f(done / 3600.0)} hours of positions in $minutes minutes, no crash; memory along the way, MB: $sizes")
        }
        main { app.routing.endDrive() }; s.close()
    }

    /** GPS places come from the script, once a second, through Android itself. */
    @Test fun i_first_fix() = tell("1C.1") {
        val s = open()
        val each = (1..8).map { main { app.gps.stop() }; Thread.sleep(1500); val a = System.nanoTime(); main { app.gps.start() }; check(until(30) { app.gps.state.value.estimate != null }) { "no position in 30 s" }; (System.nanoTime() - a) / 1e6 }
        out("1C.1", "GPS turned on, until the app has its first position: ${spread(each)} (pretend GPS, one a second: says nothing of a real aerial)")
        s.close()
    }

    /** Leaves in the middle of a drive, as if Android had closed the app. */
    @Test fun j_leave_a_drive() {
        oldham(); open()
        val all = startDrive()
        all.take(25).forEach { place(it); Thread.sleep(1000) }
        val p = all[24]; out("1G.10", "left a drive under way at ${p[0]},${p[1]}; kept: ${app.trips.left() != null}")
    }

    // --- Where memory goes: each part by itself.
    private fun native(): Long { Runtime.getRuntime().gc(); Runtime.getRuntime().runFinalization(); Thread.sleep(1500); return Debug.getNativeHeapAllocatedSize() / 100_000 }
    private fun dump(name: String) { sh("am dumpheap -n ${app.packageName} /data/local/tmp/$name.txt"); Thread.sleep(6000) }

    @Test fun k_memory_parts() {
        oldham()
        val s = open(); Thread.sleep(3000)
        fun part(name: String, times: Int, what: () -> Unit) { what(); val a = native(); repeat(times) { what() }; val b = native(); out("MEM", "$name x$times: ${(b - a) / 10.0} MB more") }
        tell("MEM") {
            part("plans only", 20) { plan(); main { app.routing.closePreview() } }
            part("plans left a while", 6) { plan(); Thread.sleep(3000); main { app.routing.closePreview() } }
            part("start and end a drive", 10) { startDrive(); main { app.routing.endDrive() } }
            val all = startDrive()
            part("the same drive's places again, no pause", 3) { all.forEach { place(it) } }
            part("standing still for 15 s", 2) { repeat(15) { place(all[5], 0.0); Thread.sleep(1000) } }
            main { app.routing.endDrive() }
        }
        s.moveToState(Lifecycle.State.CREATED); Thread.sleep(2000)
        tell("MEM") { part("whole drives with the map off the screen", 3) { startDrive().forEach { place(it) }; main { app.routing.endDrive() } } }
        s.moveToState(Lifecycle.State.RESUMED); Thread.sleep(2000)
        tell("MEM") { part("whole drives with the map on the screen", 3) { startDrive().forEach { place(it) }; main { app.routing.endDrive() } } }
    }

    @Test fun l_heap_dumps() {
        oldham(); val s = open()
        repeat(2) { startDrive().forEach { place(it) }; main { app.routing.endDrive() } }; native(); dump("h1")
        repeat(3) { startDrive().forEach { place(it) }; main { app.routing.endDrive() } }; native(); dump("h2")
        s.close()
    }
}
