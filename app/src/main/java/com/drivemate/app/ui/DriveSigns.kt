package com.drivemate.app.ui

import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.ui.theme.RoadSign

/** Road number chip in UK sign colours. */
@Composable
fun RoadChip(ref: String, style: Navigation.RefStyle, fontSize: Int = 19) {
    if (ref.isEmpty()) return
    val (bg, fg) = when (style) {
        Navigation.RefStyle.Motorway -> RoadSign.motorway to Color.White
        Navigation.RefStyle.Primary -> RoadSign.primaryGreen to RoadSign.primaryYellow
        else -> Color.White to Color(0xFF111111)
    }
    Box(
        Modifier
            .background(bg, RoundedCornerShape(5.dp))
            .border(2.dp, if (style == Navigation.RefStyle.Other) Color(0xFF111111) else Color.White, RoundedCornerShape(5.dp))
            .padding(horizontal = 7.dp, vertical = 1.dp),
    ) { Text(ref, color = fg, fontSize = fontSize.sp, fontWeight = FontWeight.Bold) }
}

@Composable
fun LimitSign(mph: Int, size: Int = 70, modifier: Modifier = Modifier, /** The map may be wrong here: the ring is broken. */ unsure: Boolean = false) {
    Box(
        modifier
            .size(size.dp)
            .background(Color.White, CircleShape)
            .then(if (!unsure) Modifier.border((size / 9).dp, RoadSign.limitRing, CircleShape) else Modifier.semantics { contentDescription = "$mph, not certain" }.drawBehind {
                val w = (size / 9).dp.toPx()
                // Eight pieces, with a clear gap between each two.
                for (k in 0 until 8) drawArc(RoadSign.limitRing, k * 45f - 90f - 14f, 28f, false, Offset(w / 2, w / 2), Size(this.size.width - w, this.size.height - w), style = Stroke(w))
            }),
        contentAlignment = Alignment.Center,
    ) { Text("$mph", color = Color(0xFF111111), fontSize = (size * 0.42).sp, fontWeight = FontWeight.Bold) }
}

/** The limit's sign, or a grey ring where the map does not know the limit: an empty place would look as if there were none. */
@Composable
internal fun LimitOrNone(mph: Int, size: Int, unsure: Boolean = false) {
    if (mph > 0) return Box(Modifier.background(Color.White, CircleShape).padding(2.dp)) { LimitSign(mph, size, unsure = unsure) }
    Box(
        Modifier.size((size + 4).dp).background(Color.White, CircleShape).border((size / 9).dp, Color(0xFF94A3B8), CircleShape).semantics { contentDescription = "Speed limit not known" },
        contentAlignment = Alignment.Center,
    ) { Text("?", color = Color(0xFF475569), fontSize = (size * 0.42).sp, fontWeight = FontWeight.Bold) }
}
