package com.drivemate.app.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.ToneGenerator
import android.speech.tts.TextToSpeech
import java.util.Locale

/**
 * Spoken directions with the phone's own voice (offline), British English, as navigation guidance audio
 * (other audio dips while it speaks). Also the single soft chime for going over the limit.
 */
class Voice(context: Context) : TextToSpeech.OnInitListener {
    private val tts = TextToSpeech(context.applicationContext, this)
    private var ready = false
    private val pending = ArrayDeque<String>()
    private val tone = ToneGenerator(AudioManager.STREAM_NOTIFICATION, 60)
    var muted = false
        set(value) {
            field = value
            if (value) {
                pending.clear()
                if (ready) tts.stop()
            }
        }

    override fun onInit(status: Int) {
        if (status != TextToSpeech.SUCCESS) return
        tts.language = Locale.UK
        tts.setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build(),
        )
        ready = true
        while (pending.isNotEmpty()) say(pending.removeFirst())
    }

    fun say(text: String) {
        if (muted) return
        if (!ready) {
            pending.addLast(text)
            return
        }
        tts.speak(text, TextToSpeech.QUEUE_ADD, null, text.hashCode().toString())
    }

    fun chime() {
        if (!muted) tone.startTone(ToneGenerator.TONE_PROP_BEEP, 180)
    }

    fun close() {
        tts.shutdown()
        tone.release()
    }
}
