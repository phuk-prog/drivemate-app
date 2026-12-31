package com.drivemate.app.voice

import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import java.io.File
import org.robolectric.annotation.Implementation
import org.robolectric.annotation.Implements
import org.robolectric.shadows.ShadowTextToSpeech

/** The phone's voice as a driver hears it: sounds as "[Turn]", words, "(cut off)", each taking the time it takes, one after the other. */
@Implements(TextToSpeech::class)
class HeardTts : ShadowTextToSpeech() {
    private val main = Handler(Looper.getMainLooper())
    private val waiting = ArrayDeque<Triple<String, String?, Long>>()
    private var now: String? = null
    private var busy = false
    private var ear: UtteranceProgressListener? = null

    init { msALetter = 71L; heard.clear(); volumes.clear(); files.clear(); last = this }

    @Implementation protected fun setOnUtteranceProgressListener(l: UtteranceProgressListener?): Int { ear = l; return 0 }
    @Implementation protected fun addEarcon(name: String, file: File): Int { files[name] = file; return 0 }
    @Implementation protected fun playEarcon(name: String, mode: Int, params: Bundle?, id: String?): Int {
        if (name !in files) return TextToSpeech.ERROR
        volumes += params?.getFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, 1f) ?: 1f
        return add("[$name]", id, 350)
    }
    @Implementation protected override fun speak(text: CharSequence?, mode: Int, params: Bundle?, id: String?): Int {
        val v = params?.getFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, 1f) ?: 1f
        if (v > 0) volumes += v
        return add(if (v == 0f) "" else text.toString(), id, 300L + (text?.length ?: 0) * msALetter)
    }
    @Implementation protected fun playSilentUtterance(ms: Long, mode: Int, id: String?): Int = add("", id, ms)
    @Implementation protected override fun stop(): Int {
        if (busy && now!!.isNotEmpty()) heard += "(cut off)"
        waiting.clear(); busy = false; now = null
        main.removeCallbacksAndMessages(null)
        return 0
    }

    private fun add(what: String, id: String?, ms: Long): Int { waiting.addLast(Triple(what, id, ms)); if (!busy) next(); return 0 }
    private fun next() {
        val (what, id, ms) = waiting.removeFirstOrNull() ?: run { busy = false; return }
        busy = true
        now = what
        if (what.isNotEmpty()) heard += what
        if (id != null) ear?.onStart(id)
        main.postDelayed({ busy = false; if (id != null) ear?.onDone(id); if (!busy) next() }, ms)
    }

    companion object {
        /** All that came out of the speaker, in order. */
        val heard = mutableListOf<String>()
        val volumes = mutableListOf<Float>()
        val files = mutableMapOf<String, File>()
        /** How fast it speaks: 71 is what is usual. */
        var msALetter = 71L
        var last: HeardTts? = null
    }
}
