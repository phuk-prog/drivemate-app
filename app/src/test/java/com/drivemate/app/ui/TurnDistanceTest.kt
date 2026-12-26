package com.drivemate.app.ui

import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** One way of saying how far: yards below a tenth of a mile, then miles. Never feet. */
@RunWith(RobolectricTestRunner::class)
@org.robolectric.annotation.GraphicsMode(org.robolectric.annotation.GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@org.robolectric.annotation.Config(application = ScreenTestApp::class, sdk = [34])
class TurnDistanceTest {
    @Test fun yards_when_close() {
        assertEquals("0 yds", turnDistanceText(0.0))
        assertEquals("70 yds", turnDistanceText(64.0))
        assertEquals("150 yds", turnDistanceText(137.0))
        assertEquals("0.1 mi", turnDistanceText(161.0))
    }

    @Test fun miles_from_a_tenth() {
        assertEquals("0.5 mi", turnDistanceText(804.672))
        assertEquals("0.9 mi", turnDistanceText(1472.0))
        assertEquals("1 mi", turnDistanceText(1609.344))
        assertEquals("1.4 mi", turnDistanceText(2253.0))
        assertEquals("12 mi", turnDistanceText(19312.0))
    }
}
