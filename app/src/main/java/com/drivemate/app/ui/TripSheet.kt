package com.drivemate.app.ui

import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.ui.theme.LocalDmColors

/** Tapping the arrival bar: add a stop (A18), or end the drive with a confirm step. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun TripSheet(
    destinationName: String, onEnd: () -> Unit, onDismiss: () -> Unit,
    startSearching: Boolean, startEnding: Boolean, searchStops: (String) -> List<Search.Result>, onAddStop: (Search.Result) -> String?,
    onBlock: (suspend (Double) -> String)?, onUnblock: (() -> Unit)?,
    stops: List<SavedPlace>, onStops: (List<SavedPlace>) -> String?, onBestOrder: suspend () -> String,
    report: Report, moving: Boolean, onHud: (() -> Unit)?, trip: Trip,
    /** The turns still to come, and how far along the way the car is. */ turns: List<Navigation.Step> = emptyList(), alongM: Double = 0.0,
    startReporting: Boolean = false,
) {
    // Typing is for a car that stands still, or for a passenger, who says so once for the whole app.
    val passenger by com.drivemate.app.data.Passenger.on.collectAsState()
    // The magnifier: what is along the way first, which needs no typing. By name is one tap further.
    var onTheWay by remember { mutableStateOf(startSearching && trip.onTheWay != null) }
    val c = LocalDmColors.current
    var reporting by remember { mutableStateOf(startReporting) }
    var listing by remember { mutableStateOf(false) }
    var comparing by remember { mutableStateOf(false) }
    var quick by remember { mutableStateOf(false) }
    var blocking by remember { mutableStateOf(false) }
    var working by remember { mutableStateOf(false) }
    var outcome by remember { mutableStateOf<String?>(null) }
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var confirming by remember { mutableStateOf(startEnding) }
    var searching by remember { mutableStateOf(startSearching && trip.onTheWay == null) }
    var query by remember { mutableStateOf("") }
    var results by remember { mutableStateOf<List<Search.Result>>(emptyList()) }
    var problem by remember { mutableStateOf<String?>(null) }
    // Offline search, off the main thread, a short pause after typing.
    LaunchedEffect(query, searching) {
        if (searching) {
            delay(250)
            results = withContext(Dispatchers.IO) { searchStops(query) }
        }
    }
    ModalBottomSheet(onDismissRequest = onDismiss, containerColor = c.surface) {
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text("Trip to $destinationName", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            if (searching) {
                // A18: add a stop. Search while driving is for the passenger; the stop is added when chosen.
                if (moving && !passenger) {
                    Text("Typing is for when you stand still.", color = c.text, fontSize = 16.sp)
                    Button(
                        onClick = { com.drivemate.app.data.Passenger.set(true) }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("I am a passenger", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                } else OutlinedTextField(
                    value = query, onValueChange = { query = it }, singleLine = true,
                    label = { Text("Add a stop") }, modifier = Modifier.fillMaxWidth(),
                )
                results.forEach { r ->
                    Button(
                        onClick = {
                            val error = onAddStop(r)
                            if (error == null) onDismiss() else problem = error
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("${r.name}${if (r.area.isBlank()) "" else ", ${r.area}"}", fontSize = 15.sp) }
                }
                if (query.isNotBlank() && results.isEmpty()) Text("No match", color = c.textMuted, fontSize = 14.sp)
                problem?.let { Text(it, color = c.text, fontSize = 14.sp, fontWeight = FontWeight.Bold) }
                Button(
                    onClick = { searching = false }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Back", fontSize = 15.sp) }
            } else if (onTheWay && trip.onTheWay != null) {
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) { OnTheWayList(trip.onTheWay, onDone = onDismiss) }
                Button(
                    onClick = { onTheWay = false; searching = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Search by name", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            } else if (quick && trip.quick != null) {
                trip.quick.invoke()
            } else if (comparing) {
                Text("TomTom's map says something else here. After the drive you can say which is right.", color = c.textMuted, fontSize = 15.sp)
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    for (a in trip.differs.filter { it.toM > alongM }) Column {
                        Text((if (a.fromM > alongM) "${distanceText(a.fromM - alongM)} · " else "Here · ") + a.what.road.ifBlank { "A road with no name" }, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
                        Text("TomTom: ${a.what.theirs}. Our map: ${a.what.ours}.", color = c.textMuted, fontSize = 15.sp)
                    }
                }
            } else if (listing) {
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) { TurnList(turns, alongM) }
            } else if (reporting) {
                ReportPage(report, moving && !passenger)
            } else if (blocking && onBlock != null) {
                Text("How much of the road ahead is blocked?", color = c.text, fontSize = 16.sp)
                listOf("550 yards" to 503.0, "Half a mile" to 805.0, "1 mile" to 1609.0).forEach { (name, metres) ->
                    Button(
                        enabled = !working,
                        onClick = {
                            working = true
                            scope.launch {
                                val done = onBlock(metres)
                                working = false
                                if (done == "Going round") onDismiss() else outcome = done
                            }
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text(name, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                }
                if (working) Text("Looking for a way round…", color = c.textMuted, fontSize = 15.sp)
                outcome?.takeIf { it.isNotEmpty() }?.let { Text(it, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold) }
            } else if (!confirming) {
                if (trip.onTheWay != null) Button(
                    onClick = { onTheWay = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Fuel, food and more on the way", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (turns.isNotEmpty()) Button(
                    onClick = { listing = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Every turn", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.why != null) {
                    var asked by remember { mutableStateOf("") }
                    if (asked.isEmpty()) Button(
                        onClick = { asked = trip.why.invoke() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("Why this way?", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                    else Text(asked, color = c.text, fontSize = 17.sp, lineHeight = 22.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.padding(vertical = 6.dp))
                }
                val differ = trip.differs.count { it.toM > alongM }
                if (differ > 0) Button(
                    onClick = { comparing = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Where TomTom's map differs: $differ", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.onShare != null) Button(
                    onClick = { trip.onShare.invoke(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Send my arrival time", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.textsTo != null) Button(
                    onClick = { trip.onStopTexts(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Stop texting ${trip.textsTo}", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                else if (trip.onTexts != null && (!moving || passenger)) Button(
                    onClick = { trip.onTexts.invoke(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Keep somebody told by text", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onBlock != null) Button(
                    onClick = { blocking = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Road ahead is blocked", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = { reporting = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Report something here", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onHud != null) Button(
                    onClick = { onHud(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Speed and turn only", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onUnblock != null) Button(
                    onClick = { onUnblock(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("The blocked road is open again", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = { searching = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Add a stop", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.quick != null) Button(
                    onClick = { quick = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Quick settings", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (moving || passenger) Button(
                    onClick = { com.drivemate.app.data.Passenger.set(!passenger) }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = if (passenger) c.action else c.surfaceLine, contentColor = if (passenger) c.onAction else c.text),
                ) { Text(if (passenger) "Passenger: on. Tap to end" else "I am a passenger", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (stops.isNotEmpty()) StopList(stops, onStops, onBestOrder)
                Button(
                    onClick = { confirming = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White),
                ) { Text("End drive", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            } else {
                Text("End this drive now?", color = c.text, fontSize = 16.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Button(onClick = onDismiss, modifier = Modifier.weight(1f).heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text)) { Text("Keep driving") }
                    Button(onClick = onEnd, modifier = Modifier.weight(1f).heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White)) { Text("End drive") }
                }
            }
        }
    }
}

/** What else can be done about the trip. [onShare]: sends the arrival time, with no place in it. Null: not offered now. */
class Trip(
    val onTheWay: OnTheWay? = null, val onShare: (() -> Unit)? = null,
    /** Keeps somebody told by text messages: who is told now, picking somebody, and no more of it. */
    val textsTo: String? = null, val onTexts: (() -> Unit)? = null, val onStopTexts: () -> Unit = {},
    /** The few settings worth changing on the way. */
    val quick: (@Composable () -> Unit)? = null,
    /** Where TomTom's map and ours disagree on this route. */
    val differs: List<Navigation.Ahead> = emptyList(),
    /** Why the route goes this way, in a sentence. */
    val why: (() -> String)? = null,
)

class Mic(val listening: Boolean, val tap: () -> Unit)

/** The dashcam, when it is on. [line]: what it has to say for a few seconds. */
class Dashcam(val filming: Boolean, val line: String?, val keep: () -> Unit)

/** What the driver can say about the road the car is on. Each gives back what was done, in words. */
class Report(val limit: (Int) -> String = { "" }, val undoLimit: () -> String = { "" }, val mark: (String) -> String = { "" }, /** Sends what was marked last to somebody the driver picks. */ val send: (() -> Unit)? = null,
    /** What is marked goes to other drivers too. */ val shared: Boolean = false,
    /** A direction was wrong: the last two minutes are kept. What it was, or "". */ val wrong: ((String) -> String)? = null)

/** One tap marks the place. The limit can be put right when standing still: it takes a look at the sign and a choice. */
@Composable
internal fun ReportPage(report: Report, moving: Boolean) {
    val c = LocalDmColors.current
    var said by remember { mutableStateOf("") }
    var undo by remember { mutableStateOf(false) }
    @Composable fun key(label: String, onClick: () -> Unit) = Button(
        onClick = onClick, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
    ) { Text(label, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
    if (report.wrong != null) {
        Text("DriveMate got it wrong", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        for (pair in listOf("Wrong turn", "Wrong lane", "Said too late", "Something else").chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (kind in pair) Button(
                onClick = { said = report.wrong.invoke(kind); undo = false }, modifier = Modifier.weight(1f).heightIn(min = 60.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
            ) { Text(kind, fontSize = 16.sp, lineHeight = 19.sp, fontWeight = FontWeight.SemiBold, textAlign = androidx.compose.ui.text.style.TextAlign.Center) }
        }
        Text("Keeps the last two minutes on this phone, to look at later.", color = c.textMuted, fontSize = 14.sp)
        if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        Text("Something on the road", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
    key("Mark this place") { said = report.mark("Marked on a drive"); undo = false }
    var marked by remember { mutableStateOf(false) }
    for (pair in listOf("Traffic", "Crash", "Police", "Blocked lane", "Bad weather", "Flood", "Pothole", "Something on the road", "Mobile speed camera", "Ice").chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (kind in pair) Button(
            onClick = { said = report.mark(kind); undo = false; marked = said.startsWith("Marked") }, modifier = Modifier.weight(1f).heightIn(min = 60.dp),
            colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
        ) { Text(kind, fontSize = 16.sp, lineHeight = 19.sp, fontWeight = FontWeight.SemiBold, textAlign = androidx.compose.ui.text.style.TextAlign.Center) }
    }
    Text(if (report.shared) "Kept on this phone, and sent to other drivers without your name." else "Kept on this phone. Other drivers see it only if you send it to them.", color = c.textMuted, fontSize = 14.sp)
    if (marked && report.send != null) {
        if (moving) Text("Stopped, you can send it to somebody from here.", color = c.textMuted, fontSize = 14.sp)
        else key("Send it to somebody") { report.send.invoke() }
    }
    if (moving) Text("Stopped, you can put the speed limit right here.", color = c.textMuted, fontSize = 14.sp)
    else {
        Text("The speed limit here is", color = c.text, fontSize = 16.sp)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            for (mph in listOf(10, 20, 30, 40, 50, 60, 70)) Box(
                Modifier.clip(CircleShape).clickable { said = report.limit(mph); undo = true }.semantics { contentDescription = "$mph miles an hour" },
            ) { LimitSign(mph, 60) }
        }
    }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    if (undo && said.isNotEmpty()) key("Undo") { said = report.undoLimit(); undo = false }
}

/** The stops still to be made: earlier, later or out, and the quickest order. */
@Composable
internal fun StopList(stops: List<SavedPlace>, onStops: (List<SavedPlace>) -> String?, onBestOrder: suspend () -> String) {
    val c = LocalDmColors.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var working by remember { mutableStateOf(false) }
    var said by remember { mutableStateOf("") }
    fun change(to: List<SavedPlace>) { said = onStops(to).orEmpty() }
    Text(if (stops.size == 1) "1 stop on the way" else "${stops.size} stops on the way", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
    androidx.compose.foundation.lazy.LazyColumn(Modifier.fillMaxWidth().heightIn(max = 260.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        items(stops.size) { i ->
            val p = stops[i]
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("${i + 1}  ${p.name}", color = c.text, fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                if (i > 0) SmallKey("↑", "${p.name} earlier", !working) { change(stops.toMutableList().apply { add(i - 1, removeAt(i)) }) }
                if (i < stops.size - 1) SmallKey("↓", "${p.name} later", !working) { change(stops.toMutableList().apply { add(i + 1, removeAt(i)) }) }
                SmallKey("×", "Leave out ${p.name}", !working) { change(stops.filterIndexed { k, _ -> k != i }) }
            }
        }
    }
    if (stops.size > 1) Button(
        enabled = !working,
        onClick = { working = true; said = ""; scope.launch { said = onBestOrder(); working = false } }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
    ) { Text(if (working) "Working out the order…" else "Quickest order", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp)
}

@Composable
internal fun SmallKey(sign: String, description: String, enabled: Boolean, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(Modifier.size(52.dp).clip(CircleShape).background(c.surfaceLine).clickable(enabled = enabled, onClick = onClick).semantics { contentDescription = description },
        contentAlignment = Alignment.Center) { Text(sign, color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold) }
}
