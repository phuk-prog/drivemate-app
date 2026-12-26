package com.drivemate.app

import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assume.assumeTrue
import org.junit.Test

/** The start check runs "write", installs the app over itself, then runs "read". */
class KeepTest {
    private val step = InstrumentationRegistry.getArguments().getString("step").orEmpty()
    private val app = InstrumentationRegistry.getInstrumentation().targetContext.applicationContext as DriveMateApp
    private val mine = Settings.Values(ThemeChoice.Night, voice = false, setupDone = true, avoidTolls = true, home = SavedPlace("1 High Street", "Wells", 51.2, -2.6),
        work = SavedPlace("Office", "Bath", 51.38, -2.36), recents = listOf(SavedPlace("Tesco", "Wells", 51.21, -2.65), SavedPlace("Wells Station", "Wells", 51.218, -2.633)), tomtomKey = "test-only-1234")
    /** Android writes settings in the background, and the end of a test stops the app at once: so wait until they are written. */
    private fun set(v: Settings.Values) {
        InstrumentationRegistry.getInstrumentation().runOnMainSync { app.settings.update { v } }
        app.getSharedPreferences("settings", android.content.Context.MODE_PRIVATE).edit().putInt("written", 1).commit()
    }

    @Test fun settings_and_key_are_kept() {
        assumeTrue(step.isNotEmpty())
        if (step == "write") return set(mine)
        assertEquals(mine, app.settings.values.value)
        set(Settings.Values())
    }
}
