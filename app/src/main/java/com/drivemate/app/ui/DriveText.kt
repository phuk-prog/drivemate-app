package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.ui.theme.LocalDmColors

/** How much smaller, if at all, [parts] in one line must be to fit [width] with [gaps] between them: every word stays whole. */
@Composable
internal fun shrinkToFit(width: Dp, gaps: Dp, parts: List<Pair<String, TextStyle>>): Float {
    val measurer = rememberTextMeasurer()
    val base = LocalTextStyle.current
    val room = with(LocalDensity.current) { (width - gaps).toPx() }
    var k = 1f
    while (k > 0.6f && parts.sumOf { (t, s) -> measurer.measure(t, base.merge(s).let { it.copy(fontSize = it.fontSize * k) }, maxLines = 1, softWrap = false).size.width + 1 } > room) k -= 0.05f
    return k
}

/** One line that gets smaller rather than lose its end. */
@Composable
internal fun OneLine(text: String, color: Color, size: Int, line: Int, weight: FontWeight) = BoxWithConstraints {
    val k = shrinkToFit(maxWidth, 0.dp, listOf(text to TextStyle(fontSize = size.sp, fontWeight = weight)))
    Text(text, color = color, fontSize = size.sp * k, lineHeight = line.sp, fontWeight = weight, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

/** [color]: how serious, as a dot; the words themselves stay dark on light or light on dark, to be read. */
@Composable
internal fun StatusLine(text: String, color: Color) {
    val c = LocalDmColors.current
    Row(Modifier.background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        if (color != c.text) Box(Modifier.size(10.dp).background(color, CircleShape))
        Text(text, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 4, overflow = TextOverflow.Ellipsis)
    }
}

/** How far, by the one formatter there is (dm::displayDistance): 2.4 mi, 0.5 mi, 0.1 mi, and yards below that; or km and m. */
internal fun turnDistanceText(metres: Double): String = distanceText(metres)
