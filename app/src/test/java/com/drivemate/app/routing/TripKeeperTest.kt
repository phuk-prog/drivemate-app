package com.drivemate.app.routing

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.ui.ScreenTestApp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import java.io.File

@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class TripKeeperTest {
    private val context: Context get() = ApplicationProvider.getApplicationContext()
    private var now = 1_000_000_000L
    private val keeper get() = TripKeeper(context) { now }
    private val trip = TripKeeper.Trip(SavedPlace("Home", "Leeds", 53.8, -1.5), listOf(SavedPlace("Tesco", "Leeds", 53.7, -1.4), SavedPlace("Stop", "", 53.6, -1.4)), 3, now - 60_000, now, 53.6, -1.3, true)

    @Test fun it_comes_back_whole_and_goes_when_the_drive_ends() {
        assertNull(keeper.left())
        keeper.save(trip)
        now += 60_000
        assertEquals(trip, keeper.left())
        keeper.forget()
        assertNull(keeper.left())
    }

    @Test fun old_damaged_or_foreign_ones_are_not_carried_on() {
        keeper.save(trip)
        now += TripKeeper.STILL_GOOD_MS + 1
        assertNull("too old", keeper.left())
        now -= 2 * TripKeeper.STILL_GOOD_MS
        assertNull("from the future", keeper.left())
        now = 1_000_000_000L
        File(context.filesDir, "trip.json").writeText("""{"v":1,"to":{"name":"Ho""")
        assertNull("cut off", keeper.left())
        File(context.filesDir, "trip.json").writeText("""{"v":99}""")
        assertNull("another version", keeper.left())
    }
}
