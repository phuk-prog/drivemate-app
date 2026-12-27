package com.drivemate.app.ui

import androidx.compose.runtime.staticCompositionLocalOf

/** What the driver wants on the driving screens. [onCompass]: the compass was tapped while the map followed the car. */
class DriveShow(val speed: Boolean = true, val limit: Boolean = true, val north: Boolean = false, val onCompass: () -> Unit = {}) {
    /** Where the car sits, as a fraction of the screen's height: low, so that more road ahead shows; in the middle where ahead can be any way. */
    val carAt: Float get() = if (north) 0.5f else 0.72f
}

val LocalDriveShow = staticCompositionLocalOf { DriveShow() }
