package com.drivemate.app.ui

import android.graphics.Bitmap
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.update.MapUpdates
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

/** The map updates card in each of its states. With DM_SHOTS set, a picture of them all. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class MapUpdatesCardTest {
    @get:Rule val rule = createComposeRule()

    @Test fun states() {
        var whole = 0
        rule.setContent {
            DriveMateTheme(ThemeChoice.Day) {
                Column(Modifier.width(412.dp).background(LocalDmColors.current.ground).padding(12.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    MapUpdatesCard(MapUpdates.Ui(checkedMs = 1, fetchedBytes = 11_400_000), "2026-12-22", {}, {})
                    MapUpdatesCard(MapUpdates.Ui(doing = "Updating North West England", fraction = 0.6f), "2026-12-22", {}, {})
                    MapUpdatesCard(MapUpdates.Ui(askBytes = 861_000_000), "", {}, { whole++ })
                }
            }
        }
        rule.onNodeWithText("Your roads are from 22 December 2026. Updated with 11 MB.").assertIsDisplayed()
        rule.onNodeWithText("Updating North West England · 60%").assertIsDisplayed()
        rule.assertNoSidewaysOverflow("map updates")
        rule.onNodeWithText("Download 861 MB").performClick()
        assertEquals(1, whole)
        System.getenv("DM_SHOTS")?.let { dir ->
            File(dir, "screen-updates.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
    }
}
