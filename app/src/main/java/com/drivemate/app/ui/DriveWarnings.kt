package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.ui.graphics.Brush
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.RouteMarkers
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign
import kotlin.math.roundToInt

/** One warning: a [RouteMarkers] picture, a lower limit's sign or live trouble's sign, and its words. */
internal data class Warning(
    val kind: Int, val text: String, val limitMph: Int = 0, val urgent: Boolean = false,
    /** Live trouble: what it is ("Queue: crash"); [text] then says how far and how long. */
    val trouble: String = "", val closed: Boolean = false,
    /** A bend too tight for the speed: 2 sharp, 3 a hairpin; to the left below zero. */
    val bend: Int = 0,
    /** An average-speed section: the average so far as a part of its limit (1: just at it); below zero: not known. */
    val average: Float = -1f,
    /** For a screen reader, where the picture does not say it. */
    val name: String = "",
)

/** What it is, in words. */
internal val Warning.title: String get() = when {
    name.isNotEmpty() -> name
    trouble.isNotEmpty() -> "Trouble ahead"
    limitMph > 0 -> "Lower limit"
    bend != 0 -> "Sharp bend to the " + if (bend > 0) "right" else "left"
    kind == RouteMarkers.HUMP -> "Speed bump"
    else -> "Speed camera"
}

/**
 * The one warning to show now, most important first: live trouble close by, a camera, a lower limit, the average
 * speed being measured, live trouble further on, a speed bump. Traffic lights are drawn at the junction itself, so they need no words here.
 */
internal fun warningFor(
    s: Navigation.State, /** Left out by the driver. */ quiet: Set<com.drivemate.app.data.Alert> = emptySet(),
    /** Children are about now. */ school: Boolean = false,
): Warning? = when {
    s.trouble.isNotEmpty() && (s.roadClosed || com.drivemate.app.data.Alert.Trouble !in quiet) && s.troubleInM in 0.0..TROUBLE_NEAR_M -> troubleWarning(s)
    s.camerasAhead > 0 && s.nextCameraM in 0.0..CAMERA_M ->
        Warning(RouteMarkers.CAMERA, cameraDistanceText(s.nextCameraM), urgent = true)
    s.lowerLimitMph > 0 && com.drivemate.app.data.Alert.LowerLimit !in quiet -> Warning(0, turnDistanceText(s.lowerLimitInM), limitMph = s.lowerLimitMph)
    s.bendKind > 0 -> Warning(0, turnDistanceText(s.bendInM), urgent = s.bendKind >= 3, bend = if (s.bendRight) s.bendKind else -s.bendKind)
    com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = false) != null -> spotWarning(com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = false)!!)
    s.sectionActive -> Warning(RouteMarkers.CAMERA, sectionText(s), urgent = s.sectionLimitMph > 0 && s.sectionMph.roundToInt() > s.sectionLimitMph,
        average = if (s.sectionLimitMph > 0 && s.sectionMph > 0 && !s.sectionWaiting) (s.sectionMph / s.sectionLimitMph).toFloat() else -1f)
    s.trouble.isNotEmpty() && (s.roadClosed || com.drivemate.app.data.Alert.Trouble !in quiet) && s.troubleInM >= 0 -> troubleWarning(s)
    s.humpsAhead > 0 && com.drivemate.app.data.Alert.Bump !in quiet && s.nextHumpM in 0.0..HUMP_M -> Warning(RouteMarkers.HUMP, turnDistanceText(s.nextHumpM))
    com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = true) != null -> spotWarning(com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = true)!!)
    else -> null
}

/** The last of all: TomTom's map says something else of the road ahead. */
internal fun differsWarning(d: Navigation.Difference): Warning =
    Warning(RouteMarkers.DIFFERS, "TomTom: ${d.theirs} · Our map: ${d.ours}", name = "The maps differ. TomTom says ${d.theirs}, ours says ${d.ours}")

/** Its picture where there is one, else the sign for any other danger; always with its name, as nobody should have to guess. */
internal fun spotWarning(s: com.drivemate.app.data.RoadSpot): Warning = Warning(
    when (s.kind) {
        com.drivemate.app.data.RoadSpot.Kind.Crossing -> RouteMarkers.LEVEL_CROSSING
        com.drivemate.app.data.RoadSpot.Kind.RedLight -> RouteMarkers.SIGNAL
        com.drivemate.app.data.RoadSpot.Kind.School -> RouteMarkers.SCHOOL
        com.drivemate.app.data.RoadSpot.Kind.Hump -> RouteMarkers.HUMP
        else -> RouteMarkers.DANGER
    },
    "${s.words} · ${turnDistanceText(s.inM)}", urgent = s.kind.alert == com.drivemate.app.data.Alert.Size, name = s.words,
)

/**
 * The average so far and how much of the section is left. "About" when it could not be measured from the start: the cameras saw more of
 * it than the phone did. It is an estimate from GPS, never a promise.
 */
internal fun sectionText(s: Navigation.State): String {
    val left = if (s.sectionLeftM > 0) " · ${turnDistanceText(s.sectionLeftM)} left" else ""
    return when {
        s.sectionWaiting -> "Average: no signal$left"
        s.sectionMph <= 0 -> "Measuring average…"
        s.sectionWhole -> "Average ${s.sectionMph.roundToInt()} mph$left"
        else -> "Average about ${s.sectionMph.roundToInt()} mph$left"
    }
}

internal fun troubleWarning(s: Navigation.State): Warning {
    val mins = (s.troubleDelayS / 60).roundToInt()
    return Warning(0, turnDistanceText(s.troubleInM) + if (mins >= 1) " · +$mins min" else "", urgent = true,
        trouble = s.trouble, closed = s.roadClosed)
}

internal const val TROUBLE_NEAR_M = 804.672 // half a mile
internal const val CAMERA_M = 804.672 // half a mile
internal const val HUMP_M = 183.0     // 200 yards

/** As for turns: one way of saying how far, everywhere (decision 6 of 26 December 2026; it was in feet when close). */
internal fun cameraDistanceText(metres: Double): String = turnDistanceText(metres)

@Composable
internal fun WarningPill(w: Warning, modifier: Modifier) {
    val c = LocalDmColors.current
    val brush = remember { RouteMarkers.Brush() }
    val name = w.title
    Row(
        modifier.clip(RoundedCornerShape(50)).background(if (w.urgent) c.trafficSlow else c.surface)
            .border(1.5.dp, if (w.urgent) c.trafficSlow else c.surfaceLine, RoundedCornerShape(50))
            // Two lines are high enough by themselves: on a small phone the card would come up to the car.
            .padding(start = 10.dp, end = 18.dp, top = if (w.trouble.isNotEmpty()) 4.dp else 8.dp, bottom = if (w.trouble.isNotEmpty()) 4.dp else 8.dp)
            .semantics { contentDescription = name },
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (w.trouble.isNotEmpty()) TroubleSign(w.closed) else if (w.limitMph > 0) LimitSign(w.limitMph, 42) else if (w.bend != 0) BendSign(w.bend) else Canvas(Modifier.size(42.dp)) {
            drawIntoCanvas {
                RouteMarkers.draw(it.nativeCanvas, brush, w.kind, "", size.width / 2, size.height / 2, size.width * 0.92f, 255, false)
            }
        }
        val ink = if (w.urgent) Color(0xFF0B1B33) else c.text
        if (w.trouble.isEmpty()) {
            // Two things in one: a line each, or neither would be big enough to read.
            if (" · " in w.text) Column {
                for ((i, t) in w.text.split(" · ", limit = 2).withIndex()) OneLine(t, ink, 18 - 2 * i, 21 - 2 * i, FontWeight.Bold)
                if (w.average >= 0) AverageBar(w.average, ink)
            }
            else OneLine(w.text, ink, 20, 24, FontWeight.Bold)
        } else Column {
            OneLine(w.trouble, ink, 18, 21, FontWeight.Bold)
            OneLine(w.text, ink, 16, 19, FontWeight.SemiBold)
        }
    }
}

/** How the average stands against the limit: the mark near the end is the limit. */
@Composable
internal fun AverageBar(share: Float, ink: Color) = Canvas(Modifier.padding(top = 4.dp).size(120.dp, 8.dp)) {
    val round = androidx.compose.ui.geometry.CornerRadius(size.height / 2)
    val limitAt = size.width * 0.8f
    drawRoundRect(ink.copy(alpha = 0.2f), cornerRadius = round)
    drawRoundRect(if (share > 1f) Color(0xFFD7261E) else Color(0xFF16A34A), size = androidx.compose.ui.geometry.Size((limitAt * share).coerceIn(size.height, size.width), size.height), cornerRadius = round)
    drawLine(ink, androidx.compose.ui.geometry.Offset(limitAt, -2.dp.toPx()), androidx.compose.ui.geometry.Offset(limitAt, size.height + 2.dp.toPx()), 2.5.dp.toPx())
}

/** The UK's bend sign: a red triangle with the way the road goes. */
@Composable
internal fun BendSign(bend: Int) = Canvas(Modifier.size(42.dp)) {
    val w = size.width
    fun triangle(inset: Float) = androidx.compose.ui.graphics.Path().apply {
        moveTo(w / 2, w * 0.06f + inset * 1.9f)
        lineTo(w * 0.98f - inset * 1.6f, w * 0.92f - inset)
        lineTo(w * 0.02f + inset * 1.6f, w * 0.92f - inset)
        close()
    }
    drawPath(triangle(0f), RoadSign.limitRing)
    drawPath(triangle(w * 0.09f), Color.White)
    val side = if (bend > 0) 1f else -1f
    fun x(v: Float) = w * (0.5f + side * v)
    val ink = Color(0xFF111111)
    val line = androidx.compose.ui.graphics.drawscope.Stroke(w * 0.085f)
    val hairpin = kotlin.math.abs(bend) >= 3
    drawPath(androidx.compose.ui.graphics.Path().apply {
        moveTo(x(-0.09f), w * 0.8f)
        if (hairpin) { lineTo(x(-0.09f), w * 0.52f); cubicTo(x(-0.09f), w * 0.38f, x(0.12f), w * 0.38f, x(0.12f), w * 0.56f) }
        else { lineTo(x(-0.09f), w * 0.66f); quadraticTo(x(-0.09f), w * 0.5f, x(0.04f), w * 0.46f) }
    }, ink, style = line)
    val tip = if (hairpin) listOf(x(0.02f) to 0.55f, x(0.22f) to 0.55f, x(0.12f) to 0.72f) else listOf(x(0.0f) to 0.37f, x(0.05f) to 0.56f, x(0.17f) to 0.41f)
    drawPath(androidx.compose.ui.graphics.Path().apply {
        moveTo(tip[0].first, w * tip[0].second); lineTo(tip[1].first, w * tip[1].second); lineTo(tip[2].first, w * tip[2].second); close()
    }, ink)
}

/** As on UK roads: a red triangle for a danger, a red disc with a white bar for a closed road. */
@Composable
internal fun TroubleSign(closed: Boolean) = Canvas(Modifier.size(42.dp)) {
    val w = size.width
    val red = RoadSign.limitRing
    if (closed) {
        drawCircle(Color.White, w * 0.48f)
        drawCircle(red, w * 0.44f)
        drawRect(Color.White, androidx.compose.ui.geometry.Offset(w * 0.2f, w * 0.42f), androidx.compose.ui.geometry.Size(w * 0.6f, w * 0.16f))
        return@Canvas
    }
    fun triangle(inset: Float) = androidx.compose.ui.graphics.Path().apply {
        moveTo(w / 2, w * 0.06f + inset * 1.9f)
        lineTo(w * 0.98f - inset * 1.6f, w * 0.92f - inset)
        lineTo(w * 0.02f + inset * 1.6f, w * 0.92f - inset)
        close()
    }
    drawPath(triangle(0f), red)
    drawPath(triangle(w * 0.1f), Color.White)
    drawRect(Color.Black, androidx.compose.ui.geometry.Offset(w * 0.465f, w * 0.38f), androidx.compose.ui.geometry.Size(w * 0.07f, w * 0.22f))
    drawCircle(Color.Black, w * 0.045f, androidx.compose.ui.geometry.Offset(w / 2, w * 0.68f))
}
