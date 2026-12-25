package com.drivemate.app

import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.voice.Voice
import org.junit.After
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * Audio focus for spoken directions, on the emulator. Skipped (not passed) when the
 * emulator has no speech engine, so a skip shows in the log.
 */
class AudioFocusTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext
    private var voice: Voice? = null

    @After fun tearDown() { voice?.close() }

    private fun readyVoice(): Voice? {
        val v = Voice(context)
        voice = v
        val deadline = System.currentTimeMillis() + 15_000
        while (!v.isReady && System.currentTimeMillis() < deadline) Thread.sleep(100)
        return if (v.isReady) v else null
    }

    @Test fun speechHoldsFocusUntilItIsDone() {
        val v = readyVoice()
        assumeTrue("no speech engine on this emulator", v != null)
        v!!.say("Turn left onto the A38")
        assertTrue("focus is held while speaking", v.holdsFocus)
        val deadline = System.currentTimeMillis() + 20_000
        while (v.holdsFocus && System.currentTimeMillis() < deadline) Thread.sleep(100)
        assertFalse("focus is given back when the last word is done", v.holdsFocus)
    }

    @Test fun muteGivesFocusBackAtOnce() {
        val v = readyVoice()
        assumeTrue("no speech engine on this emulator", v != null)
        v!!.say("Turn right onto the A4")
        assertTrue("focus is held while speaking", v.holdsFocus)
        v.muted = true
        assertFalse("muting gives focus back at once", v.holdsFocus)
    }
}
