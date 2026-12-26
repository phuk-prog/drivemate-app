package com.drivemate.app.voice

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Bundle
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Listens for one command after the driver has tapped the microphone, never by itself. Only the phone's own on-device recogniser is used:
 * where there is none the microphone is not offered, rather than sending what is said to anyone. Nothing heard is kept.
 */
class Listener(context: Context, private val onHeard: (List<String>) -> Unit) {
    enum class State { Idle, Listening, NotHeard }

    private val app = context.applicationContext
    private val _state = MutableStateFlow(State.Idle)
    val state: StateFlow<State> = _state.asStateFlow()
    private var recognizer: SpeechRecognizer? = null

    val available: Boolean by lazy { runCatching { SpeechRecognizer.isOnDeviceRecognitionAvailable(app) }.getOrDefault(false) }
    val allowed: Boolean get() = app.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED

    /** On the main thread, once our own voice has been silenced: it must not be taken for the driver. */
    fun listen() {
        if (!available || !allowed || _state.value == State.Listening) return
        val r = recognizer ?: runCatching { SpeechRecognizer.createOnDeviceSpeechRecognizer(app) }.getOrNull() ?: return
        recognizer = r
        r.setRecognitionListener(object : RecognitionListener {
            override fun onResults(results: Bundle?) {
                _state.value = State.Idle
                val said = results?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION).orEmpty()
                val sure = results?.getFloatArray(SpeechRecognizer.CONFIDENCE_SCORES)
                // Too unsure: as if nothing was heard.
                if (said.isEmpty() || (sure != null && sure.isNotEmpty() && sure[0] in 0.0f..0.35f && sure[0] > 0f)) _state.value = State.NotHeard else onHeard(said)
            }
            override fun onError(error: Int) { _state.value = State.NotHeard }
            override fun onReadyForSpeech(params: Bundle?) {}
            override fun onBeginningOfSpeech() {}
            override fun onRmsChanged(rmsdB: Float) {}
            override fun onBufferReceived(buffer: ByteArray?) {}
            override fun onEndOfSpeech() {}
            override fun onPartialResults(partialResults: Bundle?) {}
            override fun onEvent(eventType: Int, params: Bundle?) {}
        })
        _state.value = State.Listening
        r.startListening(Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            .putExtra(RecognizerIntent.EXTRA_LANGUAGE, "en-GB").putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true).putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 5))
    }

    fun stop() {
        recognizer?.destroy()
        recognizer = null
        _state.value = State.Idle
    }
}
