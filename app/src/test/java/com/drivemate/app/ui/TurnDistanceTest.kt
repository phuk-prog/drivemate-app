package com.drivemate.app.ui

import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** Plan section 14, C2: the last 0.1 mile before a turn is in feet; further out, yards and miles. */
@RunWith(RobolectricTestRunner::class)
@org.robolectric.annotation.Config(application = ScreenTestApp::class, sdk = [34])
class TurnDistanceTest {
    @Test
    fun zero_is_zero_feet() {
        assertEquals("0 ft", turnDistanceText(0.0))
    }

    @Test
    fun a_hundred_metres_is_about_330_feet_rounded_to_ten() {
        // 100 m is 328 ft, rounded to the nearest 10 ft.
        assertEquals("330 ft", turnDistanceText(100.0))
    }

    @Test
    fun just_under_a_tenth_of_a_mile_is_still_feet() {
        // 160.9 m is 528 ft, rounded to 530.
        assertEquals("530 ft", turnDistanceText(160.9))
    }

    // Beyond 0.1 mile the helper calls the native engine for yards or miles. Robolectric
    // cannot load that library, so that side of the boundary is not tested here.
}
