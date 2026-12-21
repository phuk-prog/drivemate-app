package com.drivemate.app

import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.data.SecretBox
import com.drivemate.app.data.Settings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Checks that run on the emulator in CI (in place of phone-only checks). */
class EmulatorChecksTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    @Test fun keySealRoundTrip() {
        val sealed = SecretBox.seal("test-key-123")
        assertTrue("sealed key starts with the encryption prefix", sealed.startsWith("enc1:"))
        assertFalse("sealed key does not show the key", sealed.contains("test-key-123"))
        assertEquals("test-key-123", SecretBox.open(sealed))
    }

    @Test fun keyIsStoredEncryptedAndReadBack() {
        val settings = Settings(context)
        settings.update { it.copy(tomtomKey = "test-key-123") }
        val raw = context.getSharedPreferences("settings", android.content.Context.MODE_PRIVATE).getString("tomtomKey", "")!!
        assertTrue("stored key is encrypted", raw.startsWith("enc1:"))
        assertFalse("stored key does not show the key", raw.contains("test-key-123"))
        assertEquals("key reads back after a restart", "test-key-123", Settings(context).values.value.tomtomKey)
        settings.update { it.copy(tomtomKey = "") }
    }
}
