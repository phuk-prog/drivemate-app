package com.drivemate.app.dashcam

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.hardware.display.DisplayManager
import android.media.MediaRecorder
import android.os.BatteryManager
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import android.util.Log
import android.util.Size
import android.view.Display
import com.drivemate.app.map.FrameStats
import com.drivemate.app.map.Heat
import java.io.File
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.android.asCoroutineDispatcher
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/**
 * The optional dashcam: films the road during a drive, in short pieces that are overwritten. Off unless the driver turns it on; the videos
 * stay in the app's own folder and are never sent anywhere.
 *
 * It must never get in the way of the drive. Everything here runs on a thread of its own, every fault ends in "not filming", and the
 * filming gives way first when the phone is hot, slow, low or full.
 */
class Dashcam(
    context: Context, private val scope: CoroutineScope,
    private val choice: () -> Choice,
    /** On a drive, and not there yet. */
    private val driving: () -> Boolean,
    /** Android lets the camera be started only while the app is on the screen. */
    private val onScreen: () -> Boolean,
) {
    data class Choice(val on: Boolean, val gigabytes: Int, val sound: Boolean) {
        val limit get() = gigabytes * 1_000_000_000L
    }

    /** [line]: what the driver should know now, for a few seconds. */
    data class State(val on: Boolean = false, val filming: Boolean = false, val line: String? = null)

    private val app = context.applicationContext
    val files = DashcamFiles(File(app.filesDir, "dashcam"))
    private val _state = MutableStateFlow(State())
    val state: StateFlow<State> = _state.asStateFlow()

    /** The notification is up, so Android lets the filming go on with the app off the screen. */
    @Volatile var held = false

    // Made for the first drive with the dashcam on, and then used for everything below.
    private val handler by lazy { Handler(HandlerThread("dashcam").apply { start() }.looper) }
    private val thread by lazy { handler.asCoroutineDispatcher() }
    private var watch: Job? = null
    private var hush: Job? = null

    // Only touched on the dashcam's own thread.
    private var film: Film? = null
    private var why: Why? = null
    private val said = HashSet<Why>()
    private var retryAt = 0L
    private var faults = 0
    private var slowTicks = 0
    private var ended = false

    fun allowed() = has(Manifest.permission.CAMERA)
    private fun has(p: String) = app.checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED

    /** A drive starts, or it is over. */
    fun drive(on: Boolean) {
        val was = watch
        watch = null
        was?.cancel()
        if (was != null) handler.post { guard { stopFilm() } }
        if (!on || !choice().on) {
            _state.value = State()
            return
        }
        _state.value = State(on = true)
        watch = scope.launch(thread) {
            guard { stopFilm(); files.tidy() }
            why = null
            said.clear()
            retryAt = 0
            faults = 0
            slowTicks = 0
            ended = false
            while (true) {
                guard { step() }
                delay(TICK_MS)
            }
        }
    }

    /** The big button: the last two minutes, and the piece being filmed, are not overwritten. */
    fun keep() {
        handler.post {
            guard {
                val f = film?.takeIf { it.rolling }
                f?.keep = true
                val n = files.keepSince(System.currentTimeMillis() - KEEP_MS)
                say(if (n > 0 || f != null) "Video kept" else "No video to keep")
            }
        }
    }

    /** "Stop" on the notification: no more filming on this drive. */
    fun endForThisDrive() {
        handler.post {
            guard {
                ended = true
                stopFilm()
                say("Dashcam stopped for this drive")
            }
        }
    }

    private fun say(line: String) {
        _state.update { it.copy(line = line) }
        hush?.cancel()
        hush = scope.launch(thread) {
            delay(8_000)
            _state.update { it.copy(line = null) }
        }
    }

    private fun step() {
        if (ended) return
        if (!driving()) return stopFilm() // there: the drive is done
        val c = choice()
        val f = film
        // Off the screen without Android's leave: stop before Android does.
        if (f != null && !onScreen() && !held) return stopFilm()
        val now = SystemClock.elapsedRealtime()
        val power = app.getSystemService(BatteryManager::class.java)
        val phone = Phone(allowed(), Heat.level, power?.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY)?.takeIf { it in 0..100 } ?: -1,
            power?.isCharging == true, files.room(), files.bytes(kept = true))
        slowTicks = if (f != null && onScreen() && FrameStats.worstMs > SLOW_MS) slowTicks + 1 else 0
        val stop = whyNot(phone, c.limit, why) ?: Why.Slow.takeIf { slowTicks >= 3 }
        if (stop != null) return halt(stop)
        if (f != null) {
            files.makeRoom(c.limit)
            f.check(now)
            return
        }
        if (faults >= MOST_FAULTS || !onScreen() || now < retryAt) return
        files.makeRoom(c.limit)
        // Known before it begins, so that whatever fails on the way is let go of again.
        val new = Film(c.sound && has(Manifest.permission.RECORD_AUDIO))
        film = new
        new.begin()
    }

    /** Stops, and says why the first time on a drive. */
    private fun halt(w: Why) {
        stopFilm()
        why = w
        if (w == Why.Taken || w == Why.Trouble) {
            retryAt = SystemClock.elapsedRealtime() + 60_000
            if (w == Why.Trouble) faults++
        }
        if (w == Why.Slow) faults = MOST_FAULTS // not again on this drive
        if (said.add(w)) say(w.words)
    }

    private fun stopFilm() {
        val f = film ?: return
        film = null
        f.end()
        _state.update { it.copy(filming = false) }
        runCatching { app.stopService(Intent(app, DashcamService::class.java)) }
    }

    /** Nothing that goes wrong here may reach the rest of the app. */
    private inline fun guard(what: () -> Unit) {
        try {
            what()
        } catch (e: Exception) {
            Log.w("Dashcam", "Not filming", e)
            runCatching { halt(if (e is SecurityException) Why.NotAllowed else Why.Trouble) }
        }
    }

    private fun turned(): Int = (app.getSystemService(DisplayManager::class.java)?.getDisplay(Display.DEFAULT_DISPLAY)?.rotation ?: 0) * 90

    /** One go of the camera: from opening it to letting it go. The pieces follow each other without a gap. */
    private inner class Film(private val sound: Boolean) {
        private var camera: CameraDevice? = null
        private var recorder: MediaRecorder? = null
        private var part: File? = null
        private var next: File? = null
        private var fromMs = 0L
        private var over = false
        private val openedAt = SystemClock.elapsedRealtime()
        private val upright = turned()
        private var grewAt = openedAt
        private var size = 0L
        /** Pictures are being written. */
        var rolling = false
            private set
        /** Keep the piece being filmed now. */
        var keep = false

        /** For the camera's own answers, which may come after this go is over. */
        private inline fun mine(what: () -> Unit) { if (!over && film === this) guard(what) }

        @SuppressLint("MissingPermission") // asked in step(); taken away meanwhile it throws, and guard has it
        fun begin() {
            val cameras = app.getSystemService(CameraManager::class.java)
            val id = cameras.cameraIdList.firstOrNull { cameras.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING) == CameraCharacteristics.LENS_FACING_BACK }
                ?: error("No camera on the back")
            val about = cameras.getCameraCharacteristics(id)
            val sizes = about.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)?.getOutputSizes(MediaRecorder::class.java).orEmpty()
            val picture = sizes.filter { it.width <= 1920 && it.height <= 1080 }.maxByOrNull { it.width * it.height } ?: Size(1280, 720)
            val first = files.fresh().also { part = it }
            val r = MediaRecorder(app).also { recorder = it }
            if (sound) r.setAudioSource(MediaRecorder.AudioSource.MIC)
            r.setVideoSource(MediaRecorder.VideoSource.SURFACE)
            r.setOutputFormat(MediaRecorder.OutputFormat.MPEG_4)
            r.setVideoEncoder(MediaRecorder.VideoEncoder.H264)
            r.setVideoSize(picture.width, picture.height)
            r.setVideoFrameRate(30)
            r.setVideoEncodingBitRate(8_000_000)
            if (sound) {
                r.setAudioEncoder(MediaRecorder.AudioEncoder.AAC)
                r.setAudioEncodingBitRate(96_000)
                r.setAudioSamplingRate(44_100)
            }
            r.setOrientationHint(((about.get(CameraCharacteristics.SENSOR_ORIENTATION) ?: 90) - upright + 360) % 360)
            r.setMaxFileSize(DashcamFiles.PIECE)
            r.setOutputFile(first)
            r.setOnErrorListener { _, what, _ -> mine { error("Recorder fault $what") } }
            r.setOnInfoListener { _, what, _ -> mine { told(what) } }
            r.prepare()
            val rate = about.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)?.filter { it.upper == 30 }?.minByOrNull { it.lower }
            cameras.openCamera(id, { handler.post(it) }, object : CameraDevice.StateCallback() {
                override fun onOpened(c: CameraDevice) {
                    if (over) return c.close()
                    camera = c
                    mine { join(c, r, rate) }
                }
                // Something with more right to it has the camera now, or Android has taken it back.
                override fun onDisconnected(c: CameraDevice) { c.close(); mine { halt(Why.Taken) } }
                override fun onError(c: CameraDevice, error: Int) {
                    c.close()
                    mine { halt(if (error == ERROR_CAMERA_IN_USE || error == ERROR_MAX_CAMERAS_IN_USE) Why.Taken else Why.Trouble) }
                }
            })
        }

        private fun join(c: CameraDevice, r: MediaRecorder, rate: android.util.Range<Int>?) {
            val ask = c.createCaptureRequest(CameraDevice.TEMPLATE_RECORD).apply {
                addTarget(r.surface)
                if (rate != null) set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, rate)
            }.build()
            c.createCaptureSession(SessionConfiguration(SessionConfiguration.SESSION_REGULAR, listOf(OutputConfiguration(r.surface)), { handler.post(it) },
                object : CameraCaptureSession.StateCallback() {
                    override fun onConfigured(s: CameraCaptureSession) = mine {
                        s.setRepeatingRequest(ask, null, handler)
                        r.start()
                        rolling = true
                        fromMs = System.currentTimeMillis()
                        grewAt = SystemClock.elapsedRealtime()
                        why = null
                        _state.update { it.copy(filming = true) }
                        // While the app is on the screen, as it is now, this service may be started.
                        runCatching { app.startService(Intent(app, DashcamService::class.java).putExtra(DashcamService.SOUND, sound)) }
                    }
                    override fun onConfigureFailed(s: CameraCaptureSession) = mine { halt(Why.Trouble) }
                }))
        }

        private fun told(what: Int) {
            when (what) {
                MediaRecorder.MEDIA_RECORDER_INFO_MAX_FILESIZE_APPROACHING -> if (next == null) files.fresh().let { next = it; recorder?.setNextOutputFile(it) }
                MediaRecorder.MEDIA_RECORDER_INFO_NEXT_OUTPUT_FILE_STARTED -> {
                    val now = System.currentTimeMillis()
                    part?.let { files.finish(it, fromMs, keep) }
                    part = next
                    next = null
                    fromMs = now
                    keep = false
                    size = 0
                }
                // The next file was not ready in time: this one is whole, and the next step starts again.
                MediaRecorder.MEDIA_RECORDER_INFO_MAX_FILESIZE_REACHED -> stopFilm()
            }
        }

        /** Now and then: is it really filming, and the right way up? */
        fun check(now: Long) {
            if (!rolling) {
                if (now - openedAt > 15_000) halt(Why.Trouble)
                return
            }
            val s = part?.length() ?: 0
            if (s != size) { size = s; grewAt = now }
            if (now - grewAt > 30_000) halt(Why.Trouble)
            else if (onScreen() && turned() != upright) stopFilm() // the phone was turned: the next step starts again
        }

        fun end() {
            if (over) return
            over = true
            // Stopping throws when nothing has been written yet: then there is no video in the file.
            val whole = rolling && runCatching { recorder?.stop() }.isSuccess
            rolling = false
            runCatching { camera?.close() }
            runCatching { recorder?.release() }
            runCatching { part?.let { if (whole) files.finish(it, fromMs, keep) else it.delete() } }
            runCatching { next?.delete() }
            camera = null
            recorder = null
        }
    }

    private companion object {
        const val TICK_MS = 5_000L
        const val MOST_FAULTS = 3
        const val KEEP_MS = 120_000L
        /** A map picture that took this long, three looks running. */
        const val SLOW_MS = 400.0
    }
}
