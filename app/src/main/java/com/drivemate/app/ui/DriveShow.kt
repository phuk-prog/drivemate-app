package com.drivemate.app.ui

import androidx.compose.runtime.staticCompositionLocalOf

/** What the driver wants on the driving screens. [onCompass]: the compass was tapped while the map followed the car. */
class DriveShow(val speed: Boolean = true, val limit: Boolean = true, val north: Boolean = false,
    /** Only warnings are said; null: the voice button is just on and off. */ val alertsOnly: Boolean? = null,
    /** Warnings left out. */ val quiet: Set<com.drivemate.app.data.Alert> = emptySet(),
    /** After a wrong turn there is a new route only when the driver asks. */ val manual: Boolean = false,
    /** The calm screen: the turn, the speed, the arrival, one message or warning at a time, and one large button for the rest. */ val calm: Boolean = false, /** Less on the screen the nearer the turn is ([DriveStage]). */ val nearTurn: Boolean = true,
    /** The roads on the phone are old: their speed limits are shown as less sure. */ val oldMap: Boolean = false, val onCompass: () -> Unit = {}) {
    /** Where the car sits, as a fraction of the screen's height: low, so that more road ahead shows; in the middle where ahead can be any way. */
    val carAt: Float get() = if (north) 0.5f else 0.72f
}

val LocalDriveShow = staticCompositionLocalOf { DriveShow() }
