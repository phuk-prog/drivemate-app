package com.drivemate.app.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.MediaPlayer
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
enum class Output(val label: String) {
    Automatic("Automatic"), PhoneSpeaker("Phone speaker"), CarSpeakers("Car speakers (Android Auto)"),
    BluetoothMedia("Bluetooth, like music"), BluetoothCall("Bluetooth, like a phone call"),
}

/** Where they go when the output chosen is not connected. Never to some other device without the driver having said so. */
enum class Fallback(val label: String) { Automatic("Let Android choose"), PhoneSpeaker("Phone speaker"), ScreenOnly("Screen only, say nothing") }

/** What is said first when several lines wait. */
enum class Priority { /** Somebody may be hurt in the next seconds: stops whatever is being said. */ AtOnce, Urgent, Direction, Notice }

/** A short sound just before the words. */
enum class Sound { None, /** Two soft notes, going up: this is the turn. */ Turn, /** Two firm notes, the same: look out. */ Danger, /** One note by itself, no words: over the limit. */ Fast }

/** What directions do during a phone call. The screen always shows them. */
enum class InCalls { Silent, Vibrate, Speak }

/** How one car (or the phone by itself) likes its directions. */
data class CarSound(val output: Output = Output.Automatic, /** Quiet time before the first word; null: the usual for this output. */ val leadMs: Int? = null,
    /** The phone is to the driver's right: its buttons go to its left edge, within reach. */ val phoneOnRight: Boolean = false,
    /** When [output] is not connected. */ val fallback: Fallback = Fallback.Automatic) {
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
    /** Android Auto is connected: Android then sends directions to the car by itself. */
    private val projecting: () -> Boolean = { false },
) : TextToSpeech.OnInitListener {
    private class Line(val id: String, val text: String, val atMs: Long, val then: (() -> Unit)?, val priority: Priority, /** Asked again just before it is said. */ val holds: () -> Boolean, val sound: Sound)

    /** What became of a line. [Started]: the phone began to play it, which is as near to "heard" as a phone can tell. */
    enum class Fate { Started, Finished, CutOff, TooLate, NoSound }

    /** Told of the fate of every line, for the drive log. */
    var fate: ((String, Fate) -> Unit)? = null

    private val app = context.applicationContext
    private val audio = app.getSystemService(AudioManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val tts = TextToSpeech(app, this)
    private var ready = false
    private var closed = false

    private val queue = ArrayDeque<Line>()
    private var current: Line? = null
    private var endsMs = 0L              // about when the current line is over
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
    /** A sound before the last call for a turn, and before a danger. */
    @Volatile var sounds = true
    /** Speed cameras ahead, on the screen and aloud. */
    @Volatile var cameras = true
    /** Only what has to be heard. */
    @Volatile var brief = false
    /** The driver's time to react, of the usual. */
    @Volatile var more = 1.0
    /** Of a drive's lines only the warnings. */
    @Volatile var alertsOnly = false
    /** From when on a speed is too fast. */
    @Volatile var speedWarning = com.drivemate.app.data.SpeedWarning.AtLimit
    /** Warnings the driver does not want said. */
    @Volatile var quiet = emptySet<com.drivemate.app.data.Alert>()
    /** After a wrong turn there is a new route by itself. */
    @Volatile var autoReroute = true
    /** 0 to 1, of the phone's own volume for directions. */
    @Volatile var volume = 1f

    /** How late the first word is heard, in seconds: directions are given that much sooner. */
    val leadS: Double get() = carSound(_car.value).lead / 1000.0

    /** How long the sound before a turn's last call takes, in seconds: it is said that much sooner. */
    val soundS: Double get() = if (sounds) Tones.SECONDS else 0.0

    private val tones = Tones(app.cacheDir)

    /**
     * How fast this phone's voice speaks, in letters a second: every line begins that much sooner or later, so that its last word is out in
     * time. Learnt from the lines themselves; until there are a few, what is usual. Each voice has its own, kept on the phone.
     */
    @Volatile var lettersPerS = USUAL_RATE
        private set
    private val rates = app.getSharedPreferences("voicespeed", Context.MODE_PRIVATE)
    private val heardRates = ArrayDeque<Double>()
    private var startedMs = 0L

    private fun learn(text: String, ms: Long) {
        if (text.length < 20 || ms <= 500) return // (a short line is mostly the pause around it)
        val rate = text.length * 1000.0 / (ms - 300)
        if (rate !in 7.0..35.0) return // cut short, or held up
        heardRates.addLast(rate)
        if (heardRates.size > 9) heardRates.removeFirst()
        if (heardRates.size < 3) return
        val middle = Math.round(heardRates.sorted()[heardRates.size / 2] * 2) / 2.0
        if (middle != lettersPerS) { lettersPerS = middle; rates.edit().putFloat(speaker, middle.toFloat()).apply() }
    }

    private fun recallRate() { heardRates.clear(); lettersPerS = rates.getFloat(speaker, USUAL_RATE.toFloat()).toDouble() }

    private val devices = object : AudioDeviceCallback() {
        override fun onAudioDevicesAdded(added: Array<out AudioDeviceInfo>?) = findCar()
        override fun onAudioDevicesRemoved(removed: Array<out AudioDeviceInfo>?) = findCar()
    }

    init {
        audio.registerAudioDeviceCallback(devices, main)
        findCar()
    }

    /** Whether an output can be used now. [Output.Automatic] always can. */
    fun available(o: Output): Boolean = when (o) {
        Output.Automatic -> true
        Output.CarSpeakers -> projecting()
        else -> deviceFor(o) != null
    }

    /** Where directions come out now, in words: the output chosen, or what stands in for it. */
    fun actual(): String {
        val sound = carSound(_car.value)
        val to = way(sound) ?: return "Nowhere: ${sound.output.label} is not connected, so directions are on the screen only"
        to.device?.let { return it.words() }
        if (projecting()) return "The car, through Android Auto"
        val by = runCatching { audio.getAudioDevicesForAttributes(GUIDANCE).firstOrNull() }.getOrNull()
        return by?.words() ?: "Wherever Android plays directions"
    }

    private fun AudioDeviceInfo.words() = when (type) {
        AudioDeviceInfo.TYPE_BUILTIN_SPEAKER -> "Phone speaker"
        in BLUETOOTH -> "${productName.ifBlank { "Bluetooth" }}, like music"
        AudioDeviceInfo.TYPE_BLUETOOTH_SCO -> "${productName.ifBlank { "Bluetooth" }}, like a phone call"
        AudioDeviceInfo.TYPE_WIRED_HEADPHONES, AudioDeviceInfo.TYPE_WIRED_HEADSET, AudioDeviceInfo.TYPE_USB_HEADSET -> "Headphones"
        else -> productName.toString().ifBlank { "Another speaker" }
    }

    /** [device] null: Android's own choice. */
    private class Way(val device: AudioDeviceInfo?, val output: Output)

    /** How to play a line now; null: not at all, the screen has it. */
    private fun way(s: CarSound): Way? = when {
        s.output == Output.Automatic || (s.output == Output.CarSpeakers && projecting()) -> Way(null, Output.Automatic)
        s.output != Output.CarSpeakers && deviceFor(s.output) != null -> Way(deviceFor(s.output), s.output)
        s.fallback == Fallback.ScreenOnly -> null
        s.fallback == Fallback.PhoneSpeaker -> Way(deviceFor(Output.PhoneSpeaker), Output.PhoneSpeaker)
        else -> Way(null, Output.Automatic)
    }

    private fun findCar() {
        _car.value = outputs().firstOrNull { it.type in BLUETOOTH }?.productName?.toString()?.ifBlank { null }
    }

    private fun outputs(): List<AudioDeviceInfo> = runCatching { audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS)?.toList() }.getOrNull().orEmpty()

    /** Which of the phone's voices speaks, by Android's name for it; "": Android's choice for British English. */
    var speaker = ""
        set(value) {
            if (field == value) return
            field = value
            onMain { recallRate(); if (ready && !closed) useSpeaker() }
        }

    private fun useSpeaker() {
        val v = if (speaker.isEmpty()) null else runCatching { tts.voices?.firstOrNull { it.name == speaker } }.getOrNull()
        if (v != null) tts.voice = v else tts.language = Locale.UK
    }

    /** The English voices that are on the phone and need no signal, British ones first: Android's name, and words for the driver. */
    fun speakers(): List<Pair<String, String>> {
        if (!ready || closed) return emptyList()
        val all = runCatching { tts.voices?.toList() }.getOrNull().orEmpty()
            .filter { it.locale.language == "en" && !it.isNetworkConnectionRequired && TextToSpeech.Engine.KEY_FEATURE_NOT_INSTALLED !in it.features.orEmpty() }
            .sortedWith(compareBy({ it.locale.country != "GB" }, { it.locale.displayCountry }, { it.name }))
        val count = HashMap<String, Int>()
        return all.map { v ->
            val land = v.locale.displayCountry.ifBlank { "English" }
            v.name to "$land ${count.merge(land, 1, Int::plus)}"
        }
    }

    var muted = false
        set(value) {
            field = value
            if (value) cancel()
        }

    override fun onInit(status: Int) {
        if (status != TextToSpeech.SUCCESS) return
        main.post {
            if (closed) return@post
            recallRate()
            useSpeaker()
            for (s in Sound.entries) tones.file(s)?.let { runCatching { tts.addEarcon(s.name, it) } }
            tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
                override fun onStart(utteranceId: String?) {
                    val at = SystemClock.elapsedRealtime()
                    main.post { current?.let { if (it.id == utteranceId && made == null) { startedMs = at; fate?.invoke(it.text, Fate.Started) } } }
                }
                override fun onDone(utteranceId: String?) {
                    val at = SystemClock.elapsedRealtime()
                    main.post { current?.let { if (it.id == utteranceId && made == null && startedMs > 0) learn(it.text, at - startedMs) }; startedMs = 0; spoken(utteranceId) }
                }
                @Deprecated("Android still asks for it") override fun onError(utteranceId: String?) { main.post { finished(utteranceId) } }
                override fun onError(utteranceId: String?, errorCode: Int) { main.post { finished(utteranceId) } }
                override fun onStop(utteranceId: String?, interrupted: Boolean) { main.post { finished(utteranceId) } }
            })
            ready = true
            // The first line of all takes most of a second longer, while the voice is fetched: so one word is said now that nobody hears.
            // (Said, not made into a file: opening the way to the speaker is part of it. Music plays on.)
            if (queue.isEmpty() && !inCall()) {
                tts.setAudioAttributes(GUIDANCE)
                tts.speak("Ready", TextToSpeech.QUEUE_ADD, android.os.Bundle().apply { putFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, 0f) }, "warm")
            }
            next()
        }
    }

    /** Told of every line that is to be said, for the drive log. */
    var asked: ((String) -> Unit)? = null

    /**
     * [always]: an answer to the driver, said also when directions are muted, and not a direction to repeat. [holds]: whether it is still
     * true, asked when its turn comes: a direction for a corner already passed, or for the route before, is never said. [then]: once it
     * has been said.
     */
    fun say(text: String, always: Boolean = false, priority: Priority = Priority.Notice, holds: () -> Boolean = { true }, sound: Sound = Sound.None, then: (() -> Unit)? = null) = onMain {
        if ((muted && !always) || closed || text.isBlank()) return@onMain
        if (!always) lastSaid = text
        val line = Line("dm${count++}", text, SystemClock.elapsedRealtime(), then, priority, holds, if (sounds) sound else Sound.None)
        queue.addLast(line)
        asked?.invoke(text)
        if (cannotWait(line)) cutOff()
        next()
    }

    /** One note, for a speed over the limit, for as long as it is still [true][holds]. In the queue like a line: so it is as loud, comes out of the same speaker, and is never over words or a call. */
    fun chime(holds: () -> Boolean = { true }) = onMain {
        if (muted || closed) return@onMain
        queue.addLast(Line("dm${count++}", "", SystemClock.elapsedRealtime(), null, Priority.Notice, holds, Sound.Fast))
        next()
    }

    /** A danger, or the last call for a turn, does not wait for the end of what is only good to know. A direction being said is let finish: it is short. */
    private fun cannotWait(line: Line): Boolean {
        val now = current ?: return false
        if (!ready || !line.holds()) return false
        if (line.priority == Priority.AtOnce) return now.priority != Priority.AtOnce
        if (now.priority != Priority.Notice) return false
        val left = endsMs - SystemClock.elapsedRealtime()
        return line.priority == Priority.Urgent && left > 1_000 || line.priority == Priority.Direction && line.sound == Sound.Turn && left > 2_000
    }

    /** Stops the line being said; the sound is kept for the next one. */
    private fun cutOff() {
        current?.let { tell(it, Fate.CutOff) }
        current = null
        made = null
        main.removeCallbacks(stuck)
        tts.stop()
        stopPlayer()
    }

    private fun tell(line: Line, what: Fate) { if (line.text.isNotEmpty()) fate?.invoke(line.text, what) }

    /** Says the last line again. */
    fun again() { lastSaid?.let(::say) }

    /** What was to be said no longer holds: silence at once, and the music back. */
    fun cancel() = onMain {
        queue.clear()
        current?.let { tell(it, Fate.CutOff) }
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
        queue.removeAll { l -> (now - l.atMs > STALE_MS || !l.holds()).also { if (it) tell(l, Fate.TooLate) } }
        val line = queue.minByOrNull { it.priority }?.also { queue.remove(it) } // the first of those that matter most
        if (line == null) {
            main.removeCallbacks(letGo)
            if (focus != null) main.postDelayed(letGo, TAIL_MS)
            return
        }
        main.removeCallbacks(letGo)
        if (inCall()) when (inCalls()) {
            InCalls.Silent -> { tell(line, Fate.NoSound); return next() }
            InCalls.Vibrate -> { buzz(); return next() }
            InCalls.Speak -> {}
        }
        val sound = carSound(_car.value)
        val way = way(sound)
        if (way == null) {
            tell(line, Fate.NoSound)
            return next()
        }
        val fresh = focus == null
        // Somebody else needs the sound more (a call just starting): the screen has it.
        if (fresh && !take(way.output)) {
            tell(line, Fate.NoSound)
            return next()
        }
        current = line
        val lead = if (fresh) sound.lead else 0
        endsMs = SystemClock.elapsedRealtime() + lead + (if (line.sound == Sound.None) 0 else (Tones.SECONDS * 1000).toLong()) + (line.text.length * 1000 / lettersPerS).toLong()
        main.postDelayed(stuck, lead + 4_000L + line.text.length * 130L)
        if (way.device == null) {
            tts.setAudioAttributes(GUIDANCE)
            if (lead > 0) tts.playSilentUtterance(lead.toLong(), TextToSpeech.QUEUE_ADD, "lead")
            // (When the voice cannot play it the words come all the same.)
            val sounded = line.sound == Sound.None || tts.playEarcon(line.sound.name, TextToSpeech.QUEUE_ADD, android.os.Bundle().apply { putFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, volume) }, if (line.text.isEmpty()) line.id else "sound") == TextToSpeech.SUCCESS
            if (line.text.isEmpty()) { if (!sounded) finished(line.id) }
            else if (tts.speak(line.text, TextToSpeech.QUEUE_ADD, android.os.Bundle().apply { putFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, volume) }, line.id) != TextToSpeech.SUCCESS) finished(line.id)
        } else if (line.text.isEmpty()) {
            play(line, null)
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
        play(line, f)
    }

    /** With our own player: the line's sound, and then its words, if it has any. */
    private fun play(line: Line, f: File?) {
        val id = line.id
        val sound = carSound(_car.value)
        // It went away while the line was being made: what the driver wants then, as for any other line.
        val way = way(sound) ?: return finished(id)
        val to = way.device
        val p = MediaPlayer()
        player = p
        fun ready(file: File) {
            p.setAudioAttributes(if (way.output == Output.BluetoothCall) CALL else GUIDANCE)
            p.setDataSource(file.path)
            p.prepare()
            p.setVolume(volume, volume)
            if (to != null) p.setPreferredDevice(to)
        }
        // The sound first, then the words, with the same player: so both come out of the same speaker.
        val first = tones.file(line.sound) ?: f ?: return finished(id)
        var words = first === f || f == null
        val ok = runCatching {
            ready(first)
            if (first === f) learn(line.text, p.duration.toLong())
            p.setOnCompletionListener {
                if (words) finished(line.id)
                else {
                    words = true
                    runCatching { p.reset(); ready(f!!); learn(line.text, p.duration.toLong()); p.start() }.onFailure { finished(line.id) }
                }
            }
            p.setOnErrorListener { _, _, _ -> finished(line.id); true }
        }.isSuccess
        if (!ok) return finished(id)
        // The line itself took a moment to make: the rest of the quiet time is waited out here.
        val waited = SystemClock.elapsedRealtime() - focusAt
        main.postDelayed({ if (player === p && current === line) runCatching { p.start() }.onSuccess { tell(line, Fate.Started) }.onFailure { finished(line.id) } }, (sound.lead - waited).coerceAtLeast(0))
    }

    private fun finished(id: String?) {
        if (id == null || current?.id != id) return
        main.removeCallbacks(stuck)
        val then = current?.then
        current?.let { tell(it, Fate.Finished) }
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
        Output.Automatic, Output.CarSpeakers -> null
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

    fun close() {
        cancel()
        closed = true
        audio.unregisterAudioDeviceCallback(devices)
        tts.shutdown()
    }

    companion object {
        /** A line that has waited this long is about a place already passed. */
        const val STALE_MS = 9_000L

        /** About 165 words a minute, a phone's normal voice. */
        const val USUAL_RATE = 14.0

        /** Held on to after the last word, so that its end is not cut off. */
        const val TAIL_MS = 200L

        private val BLUETOOTH = setOf(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET, AudioDeviceInfo.TYPE_BLE_SPEAKER)
        private val GUIDANCE: AudioAttributes = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
        private val CALL: AudioAttributes = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    }
}
