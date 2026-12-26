package com.drivemate.app.engine

import com.drivemate.app.ui.ScreenTestApp
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The camera file is inside the app, and the engine can read it. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class RoadsideAssetTest {
    @Test fun camera_file_ships_and_loads() {
        Engine.version // loads the native library
        val text = Navigation.roadsideText(RuntimeEnvironment.getApplication().assets)
        assertTrue("attribution is kept", String(text, 0, 200).contains("OpenStreetMap contributors"))
        assertTrue("the lanes a person has checked are read too", String(text).contains("# drivemate-lanes-reviewed 1"))
        assertTrue("the UK has thousands of cameras", Navigation.setRoadside(text) > 3000)
    }
}
