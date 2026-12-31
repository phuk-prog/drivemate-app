package com.drivemate.app.voice

import android.content.Context
import android.media.AudioManager
import android.os.Looper
import android.speech.tts.TextToSpeech
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.ui.ScreenTestApp
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowTextToSpeech
import java.time.Duration

/** What is said, in which order, what is dropped, and that the music always comes back. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class VoiceTest {
    private val context: Context get() = ApplicationProvider.getApplicationContext()
    private val audio get() = shadowOf(context.getSystemService(AudioManager::class.java))
    private var calls = InCalls.Silent
    private val voice = Voice(context, inCalls = { calls })
    private val tts get() = shadowOf(ShadowTextToSpeech.getLastTextToSpeechInstance())

    private fun ready() { tts.onInitListener.onInit(TextToSpeech.SUCCESS); idle() }
    private fun idle(ms: Long = 0) = shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms))
    private fun held() = audio.lastAudioFocusRequest != null && audio.lastAbandonedAudioFocusRequest == null

    @After fun close() = voice.close()

    @Test fun lines_wait_for_the_voice_and_come_in_order() {
        voice.say("Turn left"); voice.say("Turn right")
        ready()
        idle(5_000)
        assertEquals(listOf("Turn left", "Turn right"), tts.spokenTextList.filter { it.isNotBlank() && it != "Ready" })
        assertNotNull("the music comes back", audio.lastAbandonedAudioFocusRequest)
    }

    @Test fun a_new_route_silences_what_was_to_come() {
        voice.say("In 200 yards, turn left"); voice.say("Turn left")
        voice.cancel()
        ready()
        idle(3_000)
        assertEquals(emptyList<String>(), tts.spokenTextList.filter { it.isNotBlank() && it != "Ready" })
        assertTrue(!held())
    }

    @Test fun an_old_line_is_not_said() {
        voice.say("Turn left")
        idle(Voice.STALE_MS + 1_000)
        ready()
        assertEquals(emptyList<String>(), tts.spokenTextList.filter { it.isNotBlank() && it != "Ready" })
    }

    @Test fun during_a_call_the_screen_has_it_unless_wanted() {
        ready()
        context.getSystemService(AudioManager::class.java).mode = AudioManager.MODE_IN_CALL
        voice.say("Turn left"); idle(2_000)
        assertEquals(emptyList<String>(), tts.spokenTextList.filter { it.isNotBlank() && it != "Ready" })
        assertNull("the call keeps its sound", audio.lastAudioFocusRequest)
        calls = InCalls.Speak
        voice.say("Turn right"); idle(5_000)
        assertEquals("Turn right", tts.lastSpokenText)
    }

    @Test fun refused_the_sound_it_stays_quiet_and_lets_go() {
        ready()
        audio.setNextFocusRequestResponse(AudioManager.AUDIOFOCUS_REQUEST_FAILED)
        voice.say("Turn left"); idle(2_000)
        assertEquals(emptyList<String>(), tts.spokenTextList.filter { it.isNotBlank() && it != "Ready" })
    }

    @Test fun each_car_has_its_own_wait() {
        assertEquals(300, CarSound().lead)
        assertEquals(900, CarSound(Output.BluetoothCall).lead)
        assertEquals(CarSound.MAX_LEAD_MS, CarSound(Output.BluetoothMedia, 9_000).lead)
    }
}
