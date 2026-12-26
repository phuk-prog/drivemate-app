package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Planner
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt

/** Why you might pick this route, in a few words. */
fun reason(o: Planner.Option, all: List<Planner.Option>): String {
    val best = all.first()
    if (o.index == 0) return "Suggested"
    val shortest = all.minBy { it.metres }
    if (o == shortest && best.metres - o.metres > 1600) return "Shortest, ${distanceText(best.metres - o.metres)} less"
    if (best.motorwayM - o.motorwayM > 3000) return "Less motorway"
    if (o.motorwayM - best.motorwayM > 3000) return "More motorway"
    return "Another way"
}

/** The route preview: the routes on the map, one card each, and Go. */
@Composable
fun PreviewScreen(
    map: @Composable (Modifier) -> Unit,
    preview: RoutingController.Preview,
    startError: String?,
    onSelect: (Int) -> Unit,
    onGo: () -> Unit,
    onBack: () -> Unit,
    /** Said when the routes start from a rough position; empty when it is a good one. */
    fromWhere: String = "",
) {
    val c = LocalDmColors.current
    Box(Modifier.fillMaxSize().background(c.ground)) {
        map(Modifier.fillMaxSize())
        Column(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                RoundButton(Glyph.Back, "Back", onClick = onBack)
                Column(Modifier.weight(1f).background(c.surface, RoundedCornerShape(16.dp)).padding(horizontal = 14.dp, vertical = 8.dp)) {
                    Text(preview.to.name, color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    if (preview.to.area.isNotEmpty()) Text(preview.to.area, color = c.textMuted, fontSize = 14.sp, maxLines = 1)
                }
            }
            Box(Modifier.weight(1f))
            Column(
                Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(20.dp)).padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val plan = preview.plan
                when {
                    preview.planning -> Text("Planning routes…", color = c.text, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    plan == null -> Text(preview.error ?: "No route", color = c.danger, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    else -> {
                        for (o in plan.options) RouteCard(o, plan.options, o.index == preview.selected, preview.traffic[o.index]?.delayS) { onSelect(o.index) }
                        plan.options.getOrNull(preview.selected)?.firstAction?.takeIf { it.isNotBlank() }?.let {
                            Text("At the start · $it", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.Bold)
                        }
                        for (w in preview.weather.orEmpty().take(3)) Text(w.text, color = c.trafficSlow, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        if (fromWhere.isNotEmpty()) Text(fromWhere, color = c.textMuted, fontSize = 14.sp)
                        startError?.let { Text(it, color = c.danger, fontSize = 14.sp) }
                        Button(
                            onClick = onGo, modifier = Modifier.fillMaxWidth().heightIn(min = 60.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand), shape = RoundedCornerShape(16.dp),
                        ) { Text("Go", fontSize = 22.sp, fontWeight = FontWeight.Bold) }
                    }
                }
            }
        }
    }
}

@Composable
private fun RouteCard(o: Planner.Option, all: List<Planner.Option>, selected: Boolean, delayS: Double?, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 64.dp)
            .background(if (selected) c.ground else c.surface, RoundedCornerShape(14.dp))
            .border(2.dp, if (selected) c.route else c.surfaceLine, RoundedCornerShape(14.dp))
            .clickable(onClick = onClick).padding(horizontal = 14.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(durationText(o.secondsWith(delayS)), color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
                val extra = ((o.seconds - all.first().seconds) / 60).roundToInt()
                if (o.index > 0 && extra != 0 && delayS == null) Text(if (extra > 0) "+$extra min" else "$extra min", color = c.textMuted, fontSize = 15.sp)
            }
            val via = if (o.via.isEmpty()) "" else " · via ${o.via.joinToString(", ")}"
            Text(distanceText(o.metres) + via, color = c.textMuted, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            val traffic = when {
                delayS == null -> null
                delayS >= 60 -> "Traffic +${(delayS / 60).roundToInt()} min"
                else -> "Delay under 1 min"
            }
            val notes = listOfNotNull("Road closed on this way".takeIf { o.closed }, reason(o, all).takeIf { !o.closed }, traffic, "Toll".takeIf { o.toll && o.charges.isEmpty() }, "Ferry".takeIf { o.ferry })
            val over = o.limits.filter { !it.endsThere }
            for (l in over.take(2)) Text(l.text + " on this way", color = c.danger, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
            if (over.isEmpty()) o.limits.firstOrNull()?.let { Text(it.text, color = c.textMuted, fontSize = 14.sp) }
            for (x in o.charges) Text(x.text, color = if (x.banned) c.danger else c.trafficSlow, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
            Text(notes.joinToString(" · "), color = if (o.closed) c.danger else if (o.index == 0) c.ok else c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
        }
        Column(horizontalAlignment = Alignment.End) {
            Text("Arrive", color = c.textMuted, fontSize = 13.sp)
            Text(arrivalText(o.secondsWith(delayS)), color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        }
    }
}
