package com.drivemate.app.whole

import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.voice.HeardTts
import com.drivemate.app.voice.VoiceControl
import kotlinx.coroutines.launch
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** What the driver says aloud on a drive, and what comes of it: an answer to every one, and nothing big without a yes. */
@RunWith(RobolectricTestRunner::class)
@Config(application = DriveMateApp::class, sdk = [34])
class VoiceControlTest {
    private val r = RealApp()
    private val app get() = r.app
    private val d = r.drive().also { d -> r.along(d) { it < 6 }; r.pass(8_000); r.along(d) { it < 2 }; r.pass(6_000) }
    private val asked = mutableListOf<VoiceControl.Ask>().also { l -> app.scope.launch { app.control.asks.collect { l += it } } }

    /** Says it, and gives the answer. */
    private fun say(vararg guesses: String): String { app.voice.cancel(); HeardTts.heard.clear(); app.control.heard(guesses.toList()); r.pass(600); r.until(2) { r.heard.isNotEmpty() }; return r.heard.firstOrNull().orEmpty() }

    @Test fun every_question_has_an_answer() {
        assertTrue(say("how long left").matches(Regex("\\d+ minutes?, arriving at \\d\\d:\\d\\d")))
        assertEquals("The map does not know the limit here", say("what is the speed limit"))
        app.correctLimit(30); r.along(d) { it < 2 }
        assertEquals("30 miles an hour, by the map", say("what is the speed limit"))
        assertTrue(say("why this way").length > 10)
        assertEquals("I know no fuel prices on this way", say("find cheap petrol").let { r.pass(4_000); r.until(5) { r.heard.size > 1 }; r.heard.last() })
        assertEquals("Sorry, I did not get that", say("the weather is nice"))
        assertEquals("That place is not set yet", say("take me home"))
        assertEquals("I cannot find zzyzx road on the map", say("take me to zzyzx road"))
    }

    @Test fun ending_the_drive_needs_a_clear_yes() {
        assertEquals("Shall I end the drive?", say("end navigation"))
        assertEquals("OK, as it is", say("banana")); assertTrue(asked.isEmpty())
        say("end navigation"); assertEquals("OK, as it is", say("no")); assertTrue(asked.isEmpty())
        say("end navigation"); say("yes"); assertEquals(listOf<VoiceControl.Ask>(VoiceControl.Ask.End), asked)
        assertEquals("a yes by itself is to nothing", "Sorry, I did not get that", say("yes"))
        say("end navigation"); r.pass(21_000); say("yes")
        assertEquals("too late: forgotten", 1, asked.size)
    }

    @Test fun home_is_asked_first() {
        val home = SavedPlace("Home", "", 53.52, -2.09)
        app.settings.update { it.copy(home = home) }
        assertEquals("Shall I take you home instead?", say("take me home")); say("yes")
        assertEquals(listOf<VoiceControl.Ask>(VoiceControl.Ask.GoTo(home)), asked)
    }

    @Test fun mute_unmute_and_reports() {
        say("mute"); assertFalse(app.settings.values.value.voice)
        assertEquals("Directions on", say("unmute")); assertTrue(app.settings.values.value.voice)
        assertEquals("Marked", say("report pothole")); assertEquals("Pothole", app.mistakes.all.value.last().kind)
        assertEquals("Police. Marked", say("police ahead"))
        assertEquals("guesses that do not agree do nothing", "Sorry, I did not get that", say("mute", "end navigation"))
        assertTrue(app.settings.values.value.voice)
    }

    @Test fun a_wrong_limit_is_put_right_after_a_yes() {
        assertEquals("Shall I put the limit here at 20?", say("the limit here is twenty"))
        assertTrue(say("yes").startsWith("20 mph on "))
        r.along(d) { it < 2 }
        assertEquals(20, d.ui.value.state!!.speedLimitMph)
    }
}
