package com.drivemate.app.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.ToneGenerator
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import java.util.Locale

/**
 * Spoken directions with the phone's own voice (offline), British English, as navigation guidance audio.
 * While a direction is being spoken the app holds transient audio focus, so music and podcasts duck
 * and come back when the last word is done. Also the single soft chime for going over the limit.
 */
class Voice(context: Context) : TextToSpeech.OnInitListener {
    private val audio = context.applicationContext.getSystemService(AudioManager::class.java)
    private val tts = TextToSpeech(context.applicationContext, this)
    private var ready = false
    private val pending = ArrayDeque<String>()
    private val tone = ToneGenerator(AudioManager.STREAM_NOTIFICATION, 60)
    private val attributes = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
        .build()
    private val focusRequest = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
        .setAudioAttributes(attributes)
        .build()

    // Utterances still speaking, and whether we hold focus for them.
    private var inFlight = 0
    private var focused = false

    /** Test hooks: whether the speech engine is ready, and whether this app holds audio focus for speech. */
    internal val isReady: Boolean get() = ready
    internal val holdsFocus: Boolean @Synchronized get() = focused

    var muted = false
        set(value) {
            field = value
            if (value) {
                pending.clear()
                if (ready) tts.stop()
                endAll()
            }
        }

    override fun onInit(status: Int) {
        if (status != TextToSpeech.SUCCESS) return
        tts.language = Locale.UK
        tts.setAudioAttributes(attributes)
        tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(utteranceId: String?) {}
            override fun onDone(utteranceId: String?) = endOne()
            override fun onError(utteranceId: String?) = endOne()
            override fun onStop(utteranceId: String?, interrupted: Boolean) = endOne()
        })
        ready = true
        while (pending.isNotEmpty()) say(pending.removeFirst())
    }

    fun say(text: String) {
        if (muted) return
        if (!ready) {
            pending.addLast(text)
            return
        }
        beginOne()
        if (tts.speak(text, TextToSpeech.QUEUE_ADD, null, "dm" + text.hashCode()) != TextToSpeech.SUCCESS) endOne()
    }

    @Synchronized
    private fun beginOne() {
        if (!focused) focused = audio.requestAudioFocus(focusRequest) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED
        inFlight++
    }

    @Synchronized
    private fun endOne() {
        inFlight = (inFlight - 1).coerceAtLeast(0)
        if (inFlight == 0) releaseFocus()
    }

    @Synchronized
    private fun endAll() {
        inFlight = 0
        releaseFocus()
    }

    private fun releaseFocus() {
        if (focused) {
            audio.abandonAudioFocusRequest(focusRequest)
            focused = false
        }
    }

    fun chime() {
        if (!muted) tone.startTone(ToneGenerator.TONE_PROP_BEEP, 180)
    }

    fun close() {
        tts.shutdown()
        tone.release()
        endAll()
    }
}
