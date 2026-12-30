package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.RoadReviews
import com.drivemate.app.ui.theme.LocalDmColors

/**
 * After a drive: the places on it where the maps disagree, one at a time. What each of them says stands side by side, and a tap says
 * which is right; when neither is, the driver says what it was.
 */
@Composable
fun RoadReviewScreen(waiting: List<RoadReviews.Item>, onLimit: (RoadReviews.Item, Int) -> Unit, onLanes: (RoadReviews.Item, String) -> Unit,
    onSaid: (RoadReviews.Item, String) -> Unit = { _, _ -> }, onNotSure: (RoadReviews.Item) -> Unit, onDone: () -> Unit) {
    val c = LocalDmColors.current
    val total = remember { waiting.size }
    val item = waiting.firstOrNull()
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Later", onClick = onDone)
            Column {
                Text("Roads to check", color = c.text, fontSize = 24.sp, fontWeight = FontWeight.Bold)
                if (item != null) Text("${(total - waiting.size + 1).coerceIn(1, total.coerceAtLeast(1))} of ${total.coerceAtLeast(1)}", color = c.textMuted, fontSize = 14.sp)
            }
        }
        Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 4.dp).fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(16.dp)) {
            if (item == null) {
                Text("All done, thank you. DriveMate uses your answers from the next drive. They are kept on this phone.", color = c.text, fontSize = 17.sp)
                Button(onClick = onDone, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("Done", fontSize = 17.sp) }
                return@Column
            }
            val p = item.place
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(p.road.ifBlank { "A road with no name" }, color = c.text, fontSize = 26.sp, lineHeight = 30.sp, fontWeight = FontWeight.Bold)
                Text("Going ${compassWord(p.headingDeg)}" + when {
                    p.what.isNotEmpty() -> ". For ${distanceText(p.metres)}."
                    item.both -> if (p.lanes) ". The lanes just before the junction." else ". For ${distanceText(p.metres)}."
                    p.lanes && p.mapLanes.isEmpty() -> ". Our map has no lanes here."
                    p.lanes -> ". The maps disagree about the lanes."
                    p.mapMph > 0 -> ". Our map says ${p.mapMph} mph, but the maps disagree."
                    else -> ". Our map has no speed limit here."
                }, color = c.textMuted, fontSize = 15.sp)
            }
            var neither by remember(item) { mutableStateOf(false) }
            if (p.what.isNotEmpty()) {
                Text("Which is right?", color = c.text, fontSize = 19.sp, fontWeight = FontWeight.SemiBold)
                Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    for ((who, says) in listOf("DriveMate's map" to p.mapSays, "TomTom" to p.theirSays)) if (says.isNotEmpty())
                        Says(who, { onSaid(item, says) }, Modifier.weight(1f)) { Text(says, color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold) }
                }
            } else if (item.both && !neither) {
                Text("Which is right?", color = c.text, fontSize = 19.sp, fontWeight = FontWeight.SemiBold)
                if (p.lanes) {
                    Says("DriveMate's map", if (p.mapLanes.isEmpty()) null else ({ onLanes(item, p.mapLanes) })) { LaneRow(p.mapLanes) }
                    Says("TomTom", { onLanes(item, p.theirLanes) }) { LaneRow(p.theirLanes) }
                } else Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Says("DriveMate's map", if (p.mapMph == 0) null else ({ onLimit(item, p.mapMph) }), Modifier.weight(1f)) { if (p.mapMph > 0) LimitSign(p.mapMph, 96) else Text("No limit", color = c.textMuted, fontSize = 17.sp) }
                    Says("TomTom", { onLimit(item, p.theirMph) }, Modifier.weight(1f)) { LimitSign(p.theirMph, 96) }
                }
                Box(Modifier.fillMaxWidth().heightIn(min = 52.dp).border(1.5.dp, c.surfaceLine, RoundedCornerShape(14.dp)).clickable { neither = true },
                    contentAlignment = Alignment.Center) { Text("Neither", color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            } else if (p.lanes) Lanes(item, onLanes) else Limits(item, onLimit)
            Box(Modifier.fillMaxWidth().heightIn(min = 52.dp).border(1.5.dp, c.surfaceLine, RoundedCornerShape(14.dp)).clickable { onNotSure(item) },
                contentAlignment = Alignment.Center) { Text("Not sure", color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            Text("Only answer from what you saw on the road.", color = c.textMuted, fontSize = 14.sp)
        }
    }
}

/** What both maps say is still known. */
private val RoadReviews.Item.both: Boolean get() = if (place.lanes) place.theirLanes.isNotEmpty() else place.theirMph > 0

/** What one map says; a tap says that it is right. */
@Composable
private fun Says(who: String, onRight: (() -> Unit)?, modifier: Modifier = Modifier, what: @Composable () -> Unit) {
    val c = LocalDmColors.current
    Column(modifier.fillMaxWidth().clip(RoundedCornerShape(16.dp)).background(c.surface).border(1.5.dp, c.surfaceLine, RoundedCornerShape(16.dp))
        .clickable(enabled = onRight != null, onClickLabel = "$who is right") { onRight?.invoke() }.padding(14.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(who, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.Bold)
        Box(Modifier.heightIn(min = 64.dp), contentAlignment = Alignment.Center) { what() }
        if (onRight != null) Text("This is right", color = c.route, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun LaneRow(lanes: String) {
    val c = LocalDmColors.current
    if (lanes.isEmpty()) return Text("No lanes", color = c.textMuted, fontSize = 17.sp)
    Row(Modifier.background(Color(0xFF0B1B33), RoundedCornerShape(12.dp)).horizontalScroll(rememberScrollState()).padding(8.dp).semantics { contentDescription = lanes.split('|').joinToString(", ", transform = ::laneWords) },
        horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for (a in lanes.split('|')) Box(Modifier.size(44.dp, 52.dp), contentAlignment = Alignment.Center) {
            if (a.isEmpty() || a == "none") Text("–", color = Color.White, fontSize = 20.sp) else LaneArrow(a, use = true, best = false, follow = "", size = 36.dp)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Limits(item: RoadReviews.Item, onLimit: (RoadReviews.Item, Int) -> Unit) {
    val c = LocalDmColors.current
    Text("What did the speed limit sign say?", color = c.text, fontSize = 19.sp, fontWeight = FontWeight.SemiBold)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(14.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        for (mph in listOf(20, 30, 40, 50, 60, 70, 10, 5)) Box(
            Modifier.clip(CircleShape).clickable { onLimit(item, mph) }.semantics { contentDescription = "$mph mph" },
        ) { LimitSign(mph, 76) }
    }
}

private val ARROWS = listOf("through", "left", "right", "left;through", "through;right", "left;right", "none")

/** The lanes, left to right, starting from our map's. A tap changes a lane's arrow. */
@Composable
private fun Lanes(item: RoadReviews.Item, onLanes: (RoadReviews.Item, String) -> Unit) {
    val c = LocalDmColors.current
    var lanes by remember(item) { mutableStateOf(item.place.mapLanes.split('|').filter { it.isNotEmpty() }.ifEmpty { listOf("through", "through") }) }
    Text("Which arrows were painted in the lanes?", color = c.text, fontSize = 19.sp, fontWeight = FontWeight.SemiBold)
    Text("Left to right, just before the junction. Tap a lane to change its arrow.", color = c.textMuted, fontSize = 15.sp)
    Row(Modifier.fillMaxWidth().background(Color(0xFF0B1B33), RoundedCornerShape(14.dp)).horizontalScroll(rememberScrollState()).padding(12.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        lanes.forEachIndexed { i, a ->
            Box(Modifier.size(56.dp, 64.dp).border(1.5.dp, Color(0xFF5B6B84), RoundedCornerShape(10.dp))
                .clickable { lanes = lanes.toMutableList().also { it[i] = ARROWS[(ARROWS.indexOf(a) + 1) % ARROWS.size] } }
                .semantics { contentDescription = "Lane ${i + 1}: ${laneWords(a)}" }, contentAlignment = Alignment.Center) {
                if (a == "none") Text("No arrow", color = Color.White, fontSize = 14.sp, lineHeight = 14.sp, textAlign = androidx.compose.ui.text.style.TextAlign.Center)
                else LaneArrow(a, use = true, best = false, follow = "", size = 42.dp)
            }
        }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        TextButton(onClick = { if (lanes.size > 1) lanes = lanes.dropLast(1) }) { Text("One lane fewer", color = c.route, fontSize = 16.sp) }
        TextButton(onClick = { if (lanes.size < 8) lanes = lanes + "through" }) { Text("One lane more", color = c.route, fontSize = 16.sp) }
    }
    Button(onClick = { onLanes(item, lanes.joinToString("|")) }, modifier = Modifier.fillMaxWidth().widthIn(max = 480.dp).heightIn(min = 56.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("That is what I saw", fontSize = 17.sp) }
}

private fun laneWords(a: String) = a.split(';').joinToString(" and ") { it.replace('_', ' ').replace("through", "ahead").replace("none", "no arrow") }

internal fun compassWord(deg: Double): String =
    listOf("north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west")[(((deg % 360 + 360) % 360 + 22.5) / 45).toInt() % 8]

/** In Settings: the roads still to check, and forgetting the answers. */
@Composable
fun RoadReviewCard(waiting: Int, answered: Int, moving: Boolean, onOpen: () -> Unit, onForget: () -> Unit) {
    val c = LocalDmColors.current
    var armed by remember { mutableStateOf(false) }
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("Roads to check", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        Text(
            (if (waiting == 0) "None waiting." else "$waiting waiting: the maps disagree, and you drove there.") +
                (if (answered > 0) " $answered answered, used on this phone." else "") + if (waiting > 0 && moving) " Stop somewhere safe first." else "",
            color = c.textMuted, fontSize = 14.sp,
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (waiting > 0 && !moving) Button(onClick = onOpen, modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("Check them") }
            if (answered > 0) TextButton(onClick = { if (armed) onForget(); armed = !armed }) {
                Text(if (armed) "Tap again to forget all" else "Forget my answers", color = c.route)
            }
        }
    }
}
