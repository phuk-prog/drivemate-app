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
        assertEquals(listOf("Turn left", "Turn right"), HeardTts.heard)
        assertNotNull("the music comes back", audio.lastAbandonedAudioFocusRequest)
    }

    @Test fun a_new_route_silences_what_was_to_come() {
        voice.say("In 200 yards, turn left"); voice.say("Turn left")
        voice.cancel()
        ready()
        idle(3_000)
        assertEquals(emptyList<String>(), HeardTts.heard)
        assertTrue(!held())
    }

    /** Seconds count: whatever is being said stops, a direction too. Any other danger lets a direction finish. */
    @Test fun the_wrong_way_stops_every_line() {
        ready(); idle(3_000)
        voice.say("In half a mile, at the roundabout, take the 2nd exit", priority = Priority.Direction); idle(1_000)
        voice.say("The road ahead is closed", priority = Priority.Urgent); idle(200)
        assertEquals("In half a mile, at the roundabout, take the 2nd exit", HeardTts.heard.last())
        voice.say("Wrong way", priority = Priority.AtOnce); idle(200)
        assertEquals(listOf("(cut off)", "Wrong way"), HeardTts.heard.takeLast(2))
        voice.say("Wrong way again", priority = Priority.AtOnce); idle(100)
        assertEquals("not by itself", "Wrong way", HeardTts.heard.last())
        idle(9_000)
        assertEquals("then the next in line", listOf("Wrong way again", "The road ahead is closed"), HeardTts.heard.takeLast(2))
    }

    @Test fun it_learns_how_fast_the_voice_speaks() {
        ready(); idle(3_000)
        assertEquals(Voice.USUAL_RATE, voice.lettersPerS, 0.0)
        HeardTts.msALetter = 50 // 20 letters a second
        repeat(2) { voice.say("Turn left onto Station Road"); idle(5_000) }
        voice.say("Turn left"); idle(3_000)
        assertEquals("not from two lines, nor from a short one", Voice.USUAL_RATE, voice.lettersPerS, 0.0)
        voice.say("Turn left onto Station Road"); idle(5_000)
        assertEquals(20.0, voice.lettersPerS, 0.5)
        val next = Voice(context)
        shadowOf(ShadowTextToSpeech.getLastTextToSpeechInstance()).onInitListener.onInit(TextToSpeech.SUCCESS); idle(3_000)
        assertEquals("kept for the next drive", 20.0, next.lettersPerS, 0.5)
        next.speaker = "another"; idle()
        assertEquals("another voice has its own", Voice.USUAL_RATE, next.lettersPerS, 0.0)
        next.close()
    }

    @Test fun an_old_line_is_not_said() {
        voice.say("Turn left")
        idle(Voice.STALE_MS + 1_000)
        ready()
        assertEquals(emptyList<String>(), HeardTts.heard)
    }

    @Test fun during_a_call_the_screen_has_it_unless_wanted() {
        ready()
        context.getSystemService(AudioManager::class.java).mode = AudioManager.MODE_IN_CALL
        voice.say("Turn left"); idle(2_000)
        assertEquals(emptyList<String>(), HeardTts.heard)
        assertNull("the call keeps its sound", audio.lastAudioFocusRequest)
        calls = InCalls.Speak
        voice.say("Turn right"); idle(5_000)
        assertEquals("Turn right", HeardTts.heard.last())
    }

    @Test fun refused_the_sound_it_stays_quiet_and_lets_go() {
        ready()
        audio.setNextFocusRequestResponse(AudioManager.AUDIOFOCUS_REQUEST_FAILED)
        voice.say("Turn left"); idle(2_000)
        assertEquals(emptyList<String>(), HeardTts.heard)
    }

    @Test fun each_car_has_its_own_wait() {
        assertEquals(300, CarSound().lead)
        assertEquals(900, CarSound(Output.BluetoothCall).lead)
        assertEquals(CarSound.MAX_LEAD_MS, CarSound(Output.BluetoothMedia, 9_000).lead)
    }
}
