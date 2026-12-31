package com.drivemate.app.ui

import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import com.drivemate.app.ui.theme.Brand
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.delay
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign
import kotlin.math.roundToInt

/** A7, C6: the speed, and the limit's sign beside it. Red when over the limit. */
@Composable
internal fun SpeedDial(ui: DriveController.Ui, s: Navigation.State?, modifier: Modifier) {
    val c = LocalDmColors.current
    val limit = if (ui.gpsLost) 0 else s?.speedLimitMph ?: 0
    val shape = RoundedCornerShape(50)
    val show = LocalDriveShow.current
    Row(
        modifier.heightIn(min = 64.dp).clip(shape).background(if (ui.overLimit) RoadSign.limitRing else c.surface)
            .border(2.dp, if (ui.overLimit) Color.White else c.surfaceLine, shape)
            .padding(start = 14.dp, end = if ((s?.advisedMph ?: 0) > 0) 18.dp else if (limit > 0) 8.dp else 14.dp, top = 4.dp, bottom = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        if (show.speed) Column(Modifier.widthIn(min = 38.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text("${ui.speedMph}", color = if (ui.overLimit) Color.White else c.text, fontSize = 32.sp, lineHeight = 34.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            Text("mph", color = if (ui.overLimit) Color.White else c.textMuted, fontSize = 13.sp, lineHeight = 14.sp, fontWeight = FontWeight.SemiBold)
        }
        // White round the red ring: it would be lost on the red of too fast.
        if (show.limit && (limit > 0 || (s != null && s.onRoute && !s.arrived && !ui.gpsLost))) Column(horizontalAlignment = Alignment.CenterHorizontally) {
            LimitOrNone(limit, 44, unsure = show.oldMap || limitUnsure(ui))
            // Not the limit: a sign that only advises, as for an advisory 20 zone or a tight slip road.
            if (s != null && s.advisedMph > 0 && s.onRoute && !ui.gpsLost) Text("Advised ${s.advisedMph}", color = if (ui.overLimit) Color.White else c.textMuted, fontSize = 12.sp, lineHeight = 14.sp, fontWeight = FontWeight.Bold, maxLines = 1)
        }
    }
}

/** TomTom's map has another limit here than ours. */
internal fun limitUnsure(ui: DriveController.Ui): Boolean {
    val at = ui.state?.alongM ?: return false
    return ui.differs.any { !it.what.lanes && it.what.what.isEmpty() && at in it.fromM..it.toM }
}

/**
 * A13, A14, A18: how long is left in green, then the arrival time and distance; search on the left, ending the drive on the right. Down to
 * the bottom of the glass. A tap in the middle, or a pull up, opens the trip sheet.
 */
@Composable
internal fun TripBar(
    ui: DriveController.Ui, s: Navigation.State?, onTrip: () -> Unit, onSearch: () -> Unit, onEnd: () -> Unit, modifier: Modifier, shape: Shape, room: PaddingValues,
    /** A small screen: time, arrival and distance in one line, or the bar would push the warning onto the car. */ low: Boolean,
) {
    val look = DriveLook.of(LocalDmColors.current.map)
    // With live traffic (online), the delay ahead is added.
    val secs = if (s?.arrived == true) 0.0 else (s?.remainingS ?: 0.0) + (ui.trafficDelayS ?: 0.0)
    val mins = (secs / 60).roundToInt().coerceAtLeast(if (secs > 0) 1 else 0)
    val open by rememberUpdatedState(onTrip)
    // Green while traffic costs little, else amber: red is for danger. How many minutes it is stands under it, for those who see no difference.
    val late = ui.trafficDelayS ?: 0.0
    val pace = if (late < 120 || late < secs * 0.05) Brand.Emerald else Brand.Amber
    Column(
        modifier.fillMaxWidth().clip(shape).background(look.bar).border(1.dp, look.barLine, shape)
            .pointerInput(Unit) { detectVerticalDragGestures { _, dy -> if (dy < -6.dp.toPx()) open() } }
            .clickable(onClickLabel = "Trip options", onClick = onTrip).padding(room).padding(start = 12.dp, end = 12.dp, top = 6.dp, bottom = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Box(Modifier.size(36.dp, 4.dp).background(look.quiet.copy(alpha = 0.5f), CircleShape))
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            val key = if (LocalDriveShow.current.calm && !low) 64.dp else 54.dp
            BarButton(Glyph.Search, "Add a stop", Brand.Cobalt, key, onSearch)
            Column(Modifier.weight(1f).padding(horizontal = 6.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                val left = if (mins < 60) "$mins min" else "${mins / 60} h ${"%02d".format(mins % 60)}"
                val there = "${arrivalText(secs)} · ${turnDistanceText(s?.remainingM ?: 0.0)}"
                if (low) BoxWithConstraints {
                    val k = shrinkToFit(maxWidth, 12.dp, listOf(left to TextStyle(fontSize = 24.sp, fontWeight = FontWeight.Bold), there to TextStyle(fontSize = 17.sp, fontWeight = FontWeight.SemiBold)))
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Text(left, color = pace, fontSize = 24.sp * k, lineHeight = 28.sp, fontWeight = FontWeight.Bold, maxLines = 1, modifier = Modifier.alignByBaseline())
                        Text(there, color = look.ink, fontSize = 17.sp * k, lineHeight = 28.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, modifier = Modifier.alignByBaseline())
                    }
                } else {
                    OneLine(left, pace, 26, 28, FontWeight.Bold)
                    OneLine(there, look.ink, 17, 20, FontWeight.SemiBold)
                }
                if (s != null && !s.arrived && ui.stops.isNotEmpty() && s.toStopM >= 0) {
                    val stopMins = maxOf(1, (s.toStopS / 60).roundToInt())
                    Text("Next stop $stopMins min · ${ui.stops.first().name}", color = look.ink, fontSize = 13.sp, lineHeight = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    return@Column
                }
                // No traffic key: say so, rather than a made-up delay (rule B4).
                val delay = ui.trafficDelayS
                if (delay == null) Text("Traffic unavailable", color = look.quiet, fontSize = 12.sp, lineHeight = 14.sp)
                else if (delay >= 60) Text("Traffic +${(delay / 60).roundToInt()} min", color = if (delay >= 300) Brand.Amber else look.quiet, fontSize = 12.sp, lineHeight = 14.sp)
            }
            BarButton(Glyph.Close, "End drive", Color(0xFF475569), key, onEnd)
        }
    }
}

@Composable
internal fun BarButton(g: Glyph, description: String, color: Color, size: Dp, onClick: () -> Unit) {
    Box(
        Modifier.size(size).clip(CircleShape).background(color).clickable(onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, Color.White, 28.dp) }
}
