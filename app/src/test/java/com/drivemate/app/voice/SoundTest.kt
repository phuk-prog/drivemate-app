package com.drivemate.app.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.os.Looper
import android.speech.tts.TextToSpeech
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.data.Danger
import com.drivemate.app.ui.ScreenTestApp
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.time.Duration
import kotlin.math.abs
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowTextToSpeech

/** Every sound the app makes: the right one, in the right place, as loud as the words, never over them, never in a call. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class SoundTest {
    private val context: Context get() = ApplicationProvider.getApplicationContext()
    private val manager get() = context.getSystemService(AudioManager::class.java)
    private var calls = InCalls.Silent
    private val voice = Voice(context, inCalls = { calls })
    private val heard get() = HeardTts.heard

    private fun pass(ms: Long) = shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms))
    private fun ready() { shadowOf(ShadowTextToSpeech.getLastTextToSpeechInstance()).onInitListener.onInit(TextToSpeech.SUCCESS); pass(3_000) }
    @After fun close() = voice.close()

    // ---- the sounds themselves

    private class Heard(val hz: Double, val loud: Double)

    /** The two halves of a sound: how high, and how loud (0 to 1). */
    private fun listen(s: Sound): List<Heard> {
        val b = ByteBuffer.wrap(Tones(context.cacheDir).file(s)!!.readBytes()).order(ByteOrder.LITTLE_ENDIAN)
        val rate = b.getInt(24)
        val v = ShortArray((b.capacity() - 44) / 2) { b.getShort(44 + 2 * it) }
        return listOf(0.0 to 0.12, 0.15 to 0.27).map { (from, to) ->
            val part = v.slice((from * rate).toInt() until (to * rate).toInt())
            Heard(part.zipWithNext().count { (x, y) -> x < 0 && y >= 0 } / (to - from), part.maxOf { abs(it.toInt()) } / 32768.0)
        }
    }

    @Test fun a_turn_goes_up() { val (a, b) = listen(Sound.Turn); assertEquals(587.0, a.hz, 15.0); assertEquals(880.0, b.hz, 15.0); assertTrue(a.loud in 0.25..0.4 && b.loud in 0.25..0.4) }
    @Test fun a_danger_is_two_the_same_and_firmer() { val (a, b) = listen(Sound.Danger); assertEquals(a.hz, b.hz, 1.0); assertTrue(a.loud > listen(Sound.Turn)[0].loud * 1.4 && b.loud > 0.5) }
    @Test fun too_fast_is_one_note_like_neither() { val (a, b) = listen(Sound.Fast); assertTrue(a.loud > 0.35); assertEquals(0.0, b.loud, 0.0); assertTrue(listOf(Sound.Turn, Sound.Danger).all { s -> listen(s).all { abs(it.hz - a.hz) > 200 } }) }
    @Test fun none_clicks_or_is_too_long() {
        for (s in listOf(Sound.Turn, Sound.Danger, Sound.Fast)) {
            val f = Tones(context.cacheDir).file(s)!!.readBytes()
            val b = ByteBuffer.wrap(f).order(ByteOrder.LITTLE_ENDIAN)
            val v = IntArray((f.size - 44) / 2) { b.getShort(44 + 2 * it).toInt() }
            assertEquals("$s", Tones.SECONDS, v.size / b.getInt(24).toDouble(), 0.001)
            assertTrue("$s begins and ends in silence", abs(v.first()) < 50 && abs(v.last()) < 50)
            assertTrue("$s has no jump", v.asList().zipWithNext().all { (x, y) -> abs(x - y) < 9_000 })
        }
    }

    /** Which warnings are firm: what can hurt somebody now, or cost a licence. */
    @Test fun every_warning_has_the_sound_and_the_rank_it_should() {
        val firm = setOf(Danger.WrongWay, Danger.Closed, Danger.Size, Danger.Bend, Danger.Camera)
        for (d in Danger.entries) {
            assertEquals(d.name, if (d in firm) Sound.Danger else Sound.None, d.sound)
            assertEquals(d.name, if (d == Danger.WrongWay) Priority.AtOnce else if (d in firm) Priority.Urgent else Priority.Notice, d.said)
        }
    }

    // ---- when

    @Test fun the_sound_comes_right_before_its_words() {
        ready()
        voice.say("Turn left", priority = Priority.Direction, sound = Sound.Turn)
        voice.say("Speed camera ahead", priority = Priority.Urgent, sound = Sound.Danger)
        voice.say("Kept")
        pass(12_000)
        assertEquals(listOf("[Turn]", "Turn left", "[Danger]", "Speed camera ahead", "Kept"), heard)
    }

    @Test fun without_sounds_only_the_words_but_still_the_warning_of_speed() {
        voice.sounds = false
        ready()
        voice.say("Turn left", priority = Priority.Direction, sound = Sound.Turn); voice.chime()
        pass(6_000)
        assertEquals(listOf("Turn left", "[Fast]"), heard)
    }

    @Test fun what_matters_most_is_said_first() {
        voice.say("There is fog"); voice.say("Turn left", priority = Priority.Direction); voice.say("The road ahead is closed", priority = Priority.Urgent)
        ready(); pass(12_000)
        assertEquals(listOf("The road ahead is closed", "Turn left", "There is fog"), heard)
    }

    private val long = "You have driven for 2 hours. Stop for 15 minutes when you can. Woolley Edge Services is 4 miles on."

    @Test fun a_danger_does_not_wait_for_the_end_of_a_long_notice() {
        ready()
        voice.say(long); pass(1_000)
        voice.say("Wrong way. Stop when it is safe", priority = Priority.Urgent, sound = Sound.Danger); pass(400)
        assertEquals(listOf(long, "(cut off)", "[Danger]"), heard.take(3))
        pass(8_000)
        assertEquals("Wrong way. Stop when it is safe", heard.last())
    }

    @Test fun nor_does_the_last_call_for_a_turn() {
        ready()
        voice.say(long); pass(1_000)
        voice.say("Turn left", priority = Priority.Direction, sound = Sound.Turn); pass(3_000)
        assertEquals(listOf(long, "(cut off)", "[Turn]", "Turn left"), heard)
    }

    @Test fun a_direction_is_never_cut_off_and_an_early_one_waits() {
        ready()
        voice.say("Turn left onto Mill Lane, then turn right", priority = Priority.Direction); pass(500)
        voice.say("Speed camera ahead", priority = Priority.Urgent); pass(8_000)
        voice.say(long); pass(500)
        voice.say("In half a mile, turn right", priority = Priority.Direction); pass(15_000)
        assertEquals(listOf("Turn left onto Mill Lane, then turn right", "Speed camera ahead", long, "In half a mile, turn right"), heard)
    }

    @Test fun what_is_nearly_said_is_let_finish() {
        ready()
        voice.say("There is fog"); pass(700)
        voice.say("Speed camera ahead", priority = Priority.Urgent); pass(5_000)
        assertEquals(listOf("There is fog", "Speed camera ahead"), heard)
    }

    // ---- too fast

    @Test fun the_warning_of_speed_takes_its_turn_and_gives_the_music_back() {
        ready()
        voice.say("Turn left", priority = Priority.Direction); voice.chime()
        pass(200); assertTrue("not over the words", "[Fast]" !in heard)
        pass(4_000)
        assertEquals(listOf("Turn left", "[Fast]"), heard)
        val f = shadowOf(manager)
        assertEquals("the same way out as directions", AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE, f.lastAudioFocusRequest.audioFocusRequest.audioAttributes.usage)
        assertTrue("the music comes back", f.lastAbandonedAudioFocusRequest != null)
    }

    @Test fun it_is_as_loud_as_the_driver_set_the_words() {
        voice.volume = 0.4f
        ready(); voice.chime(); voice.say("Turn left", sound = Sound.Turn); pass(4_000)
        assertEquals(listOf(0.4f, 0.4f, 0.4f), HeardTts.volumes)
    }

    @Test fun it_does_not_come_when_the_car_has_slowed_down_or_directions_are_muted() {
        ready()
        var over = true
        voice.say("Turn left onto Mill Lane"); voice.chime { over }; over = false; pass(5_000)
        voice.muted = true; voice.chime(); pass(2_000)
        assertEquals(listOf("Turn left onto Mill Lane"), heard)
    }

    @Test fun nothing_sounds_in_a_phone_call_unless_the_driver_wants_it() {
        ready()
        manager.mode = AudioManager.MODE_IN_CALL
        voice.chime(); voice.say("Speed camera ahead", priority = Priority.Urgent, sound = Sound.Danger); pass(3_000)
        assertEquals(emptyList<String>(), heard)
        assertNull(shadowOf(manager).lastAudioFocusRequest)
        calls = InCalls.Vibrate
        voice.chime(); pass(2_000)
        assertEquals(emptyList<String>(), heard)
        calls = InCalls.Speak
        voice.chime(); pass(2_000)
        assertEquals(listOf("[Fast]"), heard)
    }

    @Test fun again_repeats_the_direction_and_not_an_answer() {
        ready()
        voice.say("Turn left"); voice.say("It is the quickest way", always = true); pass(8_000)
        voice.again(); pass(4_000)
        assertEquals(listOf("Turn left", "It is the quickest way", "Turn left"), heard)
    }
}
