package com.drivemate.app.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.MediaPlayer
import android.media.ToneGenerator
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.os.VibrationEffect
import android.os.VibratorManager
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.File
import java.util.Locale

/** Where the spoken directions come out. */
enum class Output { Automatic, PhoneSpeaker, BluetoothMedia, BluetoothCall }

/** What directions do during a phone call. The screen always shows them. */
enum class InCalls { Silent, Vibrate, Speak }

/** How one car (or the phone by itself) likes its directions. */
data class CarSound(val output: Output = Output.Automatic, /** Quiet time before the first word; null: the usual for this output. */ val leadMs: Int? = null,
    /** The phone is to the driver's right: its buttons go to its left edge, within reach. */ val phoneOnRight: Boolean = false) {
    val lead: Int get() = (leadMs ?: if (output == Output.BluetoothCall) 900 else 300).coerceIn(0, MAX_LEAD_MS)

    companion object { const val MAX_LEAD_MS = 1500 }
}

/**
 * Spoken directions with the phone's own voice (offline), British English, as navigation guidance audio.
 *
 * One line is spoken at a time from our own queue, so that what no longer holds can be dropped: a new route, muting or
 * the end of the drive silences what was still to come ([cancel]), and a line that has waited too long is never said.
 * While speaking the app holds transient audio focus: music goes quieter; podcasts and radio talk pause if the driver
 * likes. Focus is let go shortly after the last word, and always when something goes wrong.
 */
class Voice(
    context: Context,
    private val carSound: (car: String?) -> CarSound = { CarSound() },
    private val pauseSpeech: () -> Boolean = { true },
    private val inCalls: () -> InCalls = { InCalls.Silent },
) : TextToSpeech.OnInitListener {
    private class Line(val id: String, val text: String, val atMs: Long, val then: (() -> Unit)? = null)

    private val app = context.applicationContext
    private val audio = app.getSystemService(AudioManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val tts = TextToSpeech(app, this)
    private val tone = ToneGenerator(AudioManager.STREAM_NOTIFICATION, 60)
    private var ready = false
    private var closed = false

    private val queue = ArrayDeque<Line>()
    private var current: Line? = null
    private var made: File? = null       // the current line as a sound file, for an output Android's voice cannot be sent to
    private var player: MediaPlayer? = null
    private var focus: AudioFocusRequest? = null
    private var count = 0

    /** The last line that was meant to be heard, for "say that again". */
    var lastSaid: String? = null
        private set

    private val _car = MutableStateFlow<String?>(null)
    /** The Bluetooth car or headset the phone plays through now, or null. */
    val car: StateFlow<String?> = _car.asStateFlow()

    /** Whether very sharp bends are said. */
    @Volatile var sayBends = true
    /** Speed cameras ahead, on the screen and aloud. */
    @Volatile var cameras = true

    /** How late the first word is heard, in seconds: directions are given that much sooner. */
    val leadS: Double get() = carSound(_car.value).lead / 1000.0

    private val devices = object : AudioDeviceCallback() {
        override fun onAudioDevicesAdded(added: Array<out AudioDeviceInfo>?) = findCar()
        override fun onAudioDevicesRemoved(removed: Array<out AudioDeviceInfo>?) = findCar()
    }

    init {
        audio.registerAudioDeviceCallback(devices, main)
        findCar()
    }

    private fun findCar() {
        _car.value = outputs().firstOrNull { it.type in BLUETOOTH }?.productName?.toString()?.ifBlank { null }
    }

    private fun outputs(): List<AudioDeviceInfo> = runCatching { audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS)?.toList() }.getOrNull().orEmpty()

    var muted = false
        set(value) {
            field = value
            if (value) cancel()
        }

    override fun onInit(status: Int) {
        if (status != TextToSpeech.SUCCESS) return
        main.post {
            if (closed) return@post
            tts.language = Locale.UK
            tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
                override fun onStart(utteranceId: String?) {}
                override fun onDone(utteranceId: String?) { main.post { spoken(utteranceId) } }
                @Deprecated("Android still asks for it") override fun onError(utteranceId: String?) { main.post { finished(utteranceId) } }
                override fun onError(utteranceId: String?, errorCode: Int) { main.post { finished(utteranceId) } }
                override fun onStop(utteranceId: String?, interrupted: Boolean) { main.post { finished(utteranceId) } }
            })
            ready = true
            next()
        }
    }

    /** [always]: an answer to the driver, said also when directions are muted, and not a direction to repeat. [then]: once it has been said. */
    /** Told of every line that is to be said, for the drive log. */
    var asked: ((String) -> Unit)? = null

    fun say(text: String, always: Boolean = false, then: (() -> Unit)? = null) = onMain {
        if ((muted && !always) || closed || text.isBlank()) return@onMain
        if (!always) lastSaid = text
        queue.addLast(Line("dm${count++}", text, SystemClock.elapsedRealtime(), then))
        asked?.invoke(text)
        next()
    }

    /** Says the last line again. */
    fun again() { lastSaid?.let(::say) }

    /** What was to be said no longer holds: silence at once, and the music back. */
    fun cancel() = onMain {
        queue.clear()
        current = null
        main.removeCallbacks(stuck)
        if (ready) tts.stop()
        stopPlayer()
        release()
    }

    private fun onMain(what: () -> Unit) { if (Looper.myLooper() == main.looper) what() else main.post(what) }

    private fun next() {
        if (!ready || current != null || closed) return
        val now = SystemClock.elapsedRealtime()
        while (queue.isNotEmpty() && now - queue.first().atMs > STALE_MS) queue.removeFirst()
        val line = queue.removeFirstOrNull()
        if (line == null) {
            main.removeCallbacks(letGo)
            if (focus != null) main.postDelayed(letGo, TAIL_MS)
            return
        }
        main.removeCallbacks(letGo)
        if (inCall()) when (inCalls()) {
            InCalls.Silent -> return next()
            InCalls.Vibrate -> { buzz(); return next() }
            InCalls.Speak -> {}
        }
        val sound = carSound(_car.value)
        val fresh = focus == null
        // Somebody else needs the sound more (a call just starting): the screen has it.
        if (fresh && !take(sound.output)) return next()
        current = line
        val lead = if (fresh) sound.lead else 0
        main.postDelayed(stuck, lead + 4_000L + line.text.length * 130L)
        if (deviceFor(sound.output) == null) {
            tts.setAudioAttributes(GUIDANCE)
            if (lead > 0) tts.playSilentUtterance(lead.toLong(), TextToSpeech.QUEUE_ADD, "lead")
            if (tts.speak(line.text, TextToSpeech.QUEUE_ADD, null, line.id) != TextToSpeech.SUCCESS) finished(line.id)
        } else {
            val f = File(app.cacheDir, "voice.wav")
            made = f
            if (tts.synthesizeToFile(line.text, null, f, line.id) != TextToSpeech.SUCCESS) finished(line.id)
        }
    }

    /** The phone's voice is done with a line: it has been heard, or it is a file ready to be played. */
    private fun spoken(id: String?) {
        val line = current?.takeIf { it.id == id } ?: return
        val f = made ?: return finished(id)
        made = null
        val sound = carSound(_car.value)
        val to = deviceFor(sound.output)
        val p = MediaPlayer()
        player = p
        val ok = runCatching {
            p.setAudioAttributes(if (sound.output == Output.BluetoothCall) CALL else GUIDANCE)
            p.setDataSource(f.path)
            p.prepare()
            if (to != null) p.setPreferredDevice(to)
            p.setOnCompletionListener { finished(line.id) }
            p.setOnErrorListener { _, _, _ -> finished(line.id); true }
        }.isSuccess
        if (!ok) return finished(id)
        // The line itself took a moment to make: the rest of the quiet time is waited out here.
        val waited = SystemClock.elapsedRealtime() - focusAt
        main.postDelayed({ if (player === p && current === line) runCatching { p.start() }.onFailure { finished(line.id) } }, (sound.lead - waited).coerceAtLeast(0))
    }

    private fun finished(id: String?) {
        if (id == null || current?.id != id) return
        main.removeCallbacks(stuck)
        val then = current?.then
        current = null
        made = null
        stopPlayer()
        next()
        then?.invoke()
    }

    /** The end of a line was never told: carry on, so that the music is not left quiet for ever. */
    private val stuck = Runnable { current?.let { finished(it.id) } }
    private val letGo = Runnable { if (current == null) release() }
    private var focusAt = 0L

    private fun take(output: Output): Boolean {
        val pause = pauseSpeech() && talking()
        val r = AudioFocusRequest.Builder(if (pause) AudioManager.AUDIOFOCUS_GAIN_TRANSIENT else AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
            .setAudioAttributes(GUIDANCE).setOnAudioFocusChangeListener({ change -> if (change == AudioManager.AUDIOFOCUS_LOSS) cancel() }, main).build()
        if (audio.requestAudioFocus(r) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) return false
        focus = r
        focusAt = SystemClock.elapsedRealtime()
        // As a phone call, for cars that play nothing else over the radio: the car needs a moment to switch.
        if (output == Output.BluetoothCall) deviceFor(output)?.let { runCatching { audio.setCommunicationDevice(it) } }
        return true
    }

    private fun release() {
        main.removeCallbacks(letGo)
        val r = focus ?: return
        focus = null
        runCatching { audio.clearCommunicationDevice() }
        audio.abandonAudioFocusRequest(r)
    }

    private fun stopPlayer() {
        player?.let { runCatching { it.release() } }
        player = null
    }

    /** The device for an output, or null: leave it to Android (also when it is not connected). */
    private fun deviceFor(o: Output): AudioDeviceInfo? = when (o) {
        Output.Automatic -> null
        Output.PhoneSpeaker -> outputs().firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER }
        Output.BluetoothMedia -> outputs().firstOrNull { it.type in BLUETOOTH }
        Output.BluetoothCall -> runCatching { audio.availableCommunicationDevices.firstOrNull { it.type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO || it.type == AudioDeviceInfo.TYPE_BLE_HEADSET } }.getOrNull()
    }

    private fun inCall() = audio.mode in setOf(AudioManager.MODE_IN_CALL, AudioManager.MODE_IN_COMMUNICATION, AudioManager.MODE_RINGTONE, AudioManager.MODE_CALL_SCREENING) && focus == null

    /** A podcast, an audiobook or talk is playing: words over words cannot be followed. (Only players that say so can be told apart.) */
    private fun talking() = runCatching {
        audio.activePlaybackConfigurations.any { it.audioAttributes.usage == AudioAttributes.USAGE_MEDIA && it.audioAttributes.contentType == AudioAttributes.CONTENT_TYPE_SPEECH }
    }.getOrDefault(false)

    private fun buzz() {
        runCatching { app.getSystemService(VibratorManager::class.java)?.defaultVibrator?.vibrate(VibrationEffect.createWaveform(longArrayOf(0, 120, 90, 120), -1)) }
    }

    fun chime() {
        if (!muted) tone.startTone(ToneGenerator.TONE_PROP_BEEP, 180)
    }

    fun close() {
        cancel()
        closed = true
        audio.unregisterAudioDeviceCallback(devices)
        tts.shutdown()
        tone.release()
    }

    companion object {
        /** A line that has waited this long is about a place already passed. */
        const val STALE_MS = 9_000L

        /** Held on to after the last word, so that its end is not cut off. */
        const val TAIL_MS = 200L

        private val BLUETOOTH = setOf(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET, AudioDeviceInfo.TYPE_BLE_SPEAKER)
        private val GUIDANCE: AudioAttributes = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
        private val CALL: AudioAttributes = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    }
}
