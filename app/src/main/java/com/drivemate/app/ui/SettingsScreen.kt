package com.drivemate.app.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.semantics.Role
import com.drivemate.app.BuildConfig
import com.drivemate.app.ui.theme.Brand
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
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.RadioButton
import androidx.compose.material3.RadioButtonDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Engine
import com.drivemate.app.data.CrashLog
import com.drivemate.app.location.TraceRecorder
import com.drivemate.app.map.FrameStats
import com.drivemate.app.map.Tidying
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.voice.CarSound
import com.drivemate.app.voice.InCalls
import com.drivemate.app.voice.Output
import kotlinx.coroutines.launch
import android.content.Context
import android.content.Intent
import androidx.core.content.FileProvider
import java.io.File
import kotlin.math.roundToInt

/** Settings: how it looks, what it says, the car, the vehicle, routes and places; and a page of the rare ones: the files, the keys, the checks. */
@Composable
fun SettingsScreen(
    v: Settings.Values,
    onChange: ((Settings.Values) -> Settings.Values) -> Unit,
    offlineCard: @Composable () -> Unit,
    mapsCard: @Composable () -> Unit,
    gpsCard: @Composable () -> Unit,
    testTomTom: suspend (String) -> String,
    testHere: suspend (String) -> String,
    testHighways: suspend (String) -> String = { "" },
    /** What the TomTom key has been asked for this month, or "". */
    keyUse: String = "",
    /** Marks TomTom's lanes and DriveMate's at real junctions, saying how far it has got; null leaves it out. */
    compareLanes: (suspend ((String) -> Unit) -> String)? = null,
    /** The Bluetooth car or headset connected now, or null. */
    car: String? = null,
    musicAllowed: Boolean = true,
    onAllowMusic: () -> Unit = {},
    onTrySound: () -> Unit = {},
    onReplay: () -> Unit = {},
    /** How right the arrival times were, in words. */
    arrivals: List<String> = emptyList(),
    dashcamCard: @Composable () -> Unit = {},
    /** Open on the page of rare settings: it was left from there. */
    startAdvanced: Boolean = false,
    onBack: () -> Unit,
) {
    var advanced by rememberSaveable { mutableStateOf(startAdvanced) }
    // Each page keeps its own place.
    val high = rememberScrollState()
    val low = rememberScrollState()
    BackHandler(enabled = advanced) { advanced = false }
    if (advanced) SettingsPage("Advanced", low, { advanced = false }) {
        val c = LocalDmColors.current
        offlineCard()
        mapsCard()
        Section("Online extras") {
            Text(
                "Optional. With your own key: live traffic on the roads, crashes and closures ahead, speed limits and lanes where the key gives them, arrival times with delays, online search, " +
                    "and how many EV chargers are free. Keys stay on this phone. Without one, everything works offline.",
                color = c.textMuted, fontSize = 14.sp,
            )
            KeyRow("TomTom key", v.tomtomKey, { k -> onChange { it.copy(tomtomKey = k) } }, testTomTom)
            if (v.tomtomKey.isNotBlank() && keyUse.isNotBlank()) Text("Used this month on this phone: $keyUse.", color = c.textMuted, fontSize = 14.sp)
            if (v.tomtomKey.isNotBlank() && compareLanes != null) CompareLanes(compareLanes)
            KeyRow("HERE key (search only)", v.hereKey, { k -> onChange { it.copy(hereKey = k) } }, testHere)
            KeyRow("National Highways key (closed motorways)", v.highwaysKey, { k -> onChange { it.copy(highwaysKey = k) } }, testHighways)
            Text("Free, for \"Road and Lane Closures\". Closed motorways and big A roads in England, with or without a TomTom key. Where you go is not sent.", color = c.textMuted, fontSize = 13.sp)
            if (v.highwaysKey.isNotBlank()) Text("Powered by National Highways' Transport Data Feeds.", color = c.textMuted, fontSize = 13.sp)
        }
        Section("Weather on the way") {
            Toggle("Warn about ice, snow, wind, rain and fog", v.weather) { on -> onChange { it.copy(weather = on) } }
            Text("Needs a signal. Places along your route are sent to Open-Meteo, rounded to about two miles, and nothing about you. It is a forecast, not the state of the road.", color = c.textMuted, fontSize = 13.sp)
            if (v.weather) Text("Weather data by Open-Meteo.com, CC BY 4.0", color = c.textMuted, fontSize = 13.sp)
        }
        Section("Free traffic news: London") {
            Toggle("Crashes and closed roads in London", v.londonNews) { on -> onChange { it.copy(londonNews = on) } }
            Text("No key needed. The list for all of London is fetched, so nobody learns where you go. With a TomTom key, TomTom's news is used instead.", color = c.textMuted, fontSize = 13.sp)
            if (v.londonNews) Text("Powered by TfL Open Data. Contains OS data © Crown copyright and database rights.", color = c.textMuted, fontSize = 13.sp)
        }
        Section("Saved addresses") {
            Text("Press and hold a point on the Home map to save a numbered address for offline search.",
                color = c.textMuted, fontSize = 14.sp)
            for (place in v.addresses) {
                SavedLine("Address", place.name) { onChange { it.copy(addresses = it.addresses - place) } }
            }
        }
        Section("Average speed") {
            Text("Before driving, press and hold the start and end points on the Home map. DriveMate measures one saved section in that direction. The average is an estimate from GPS.",
                color = c.textMuted, fontSize = 14.sp)
            if (v.sectionFrom != null) {
                SavedLine("Section", if (v.sectionTo != null) "Saved on this phone" else "Choose an end point") {
                    onChange { it.copy(sectionFrom = null, sectionTo = null) }
                }
            }
        }
        Section("Arrival times") {
            val n = v.driveRatios.size
            val change = ((v.pace - 1) * 100).roundToInt()
            Text(
                if (n == 0) "Worked out from the roads, their lights and the time of day. DriveMate also learns from your own drives as you finish them, on this phone only."
                else if (n < 8) "Learning from your drives: $n of the 8 needed before it changes any times. Kept on this phone only."
                else "Learned from your last $n drives: " + when {
                    change > 0 -> "$change% longer than usual."
                    change < 0 -> "${-change}% shorter than usual."
                    else -> "about as usual."
                } + " Kept on this phone only.",
                color = c.textMuted, fontSize = 14.sp,
            )
            for (line in arrivals) Text(line, color = c.text, fontSize = 14.sp)
            if (n > 0) TextButton(onClick = { onChange { it.copy(driveRatios = emptyList()) } }) { Text("Start learning again", color = c.route) }
        }
        dashcamCard()
        gpsCard()
        Section("Drive logs (for testing)") {
            // Map speed while the map is on screen (bundle 4, item 18). Target: no frame over 33 ms (30 fps or better).
            var mapLine by remember { mutableStateOf("Map speed: shows here once the map has drawn.") }
            LaunchedEffect(Unit) {
                val memory = ArrayDeque<Tidying.Count>() // the last minute
                while (true) {
                    memory.addLast(Tidying.count())
                    if (memory.size > 61) memory.removeFirst()
                    val f = FrameStats.fps
                    mapLine = if (f <= 0.0) "Map speed: shows here once the map has drawn."
                        else "Map: %.0f frames a second, slowest frame %.0f ms, a new position drawn within %.0f ms (last 5 s)".format(f, FrameStats.worstMs, FrameStats.answerMs)
                    val tidy = Tidying.words(memory.first(), memory.last())
                    if (tidy.isNotEmpty()) mapLine += "\n$tidy"
                    kotlinx.coroutines.delay(1000)
                }
            }
            Text(mapLine, color = c.textMuted, fontSize = 13.sp)
            Toggle("Record drives on this phone", v.recordDrives) { on -> onChange { it.copy(recordDrives = on) } }
            Text("Where you were, what was shown and said, and how the phone did. Never sent anywhere. The last ten drives, for two weeks.", color = c.textMuted, fontSize = 13.sp)
            TextButton(onClick = onReplay) { Text("Look at recorded drives", color = c.route, fontSize = 16.sp) }
            val ctx = LocalContext.current
            val latest = remember { TraceRecorder.latest(File(ctx.filesDir, TraceRecorder.DIR)) }
            Text(if (latest == null) "No drive log yet." else "Latest: ${latest.name}", color = c.textMuted, fontSize = 13.sp)
            if (latest != null) Box(
                Modifier.fillMaxWidth().heightIn(min = 48.dp).background(c.action, RoundedCornerShape(12.dp))
                    .clickable { shareTrace(ctx, latest) },
                contentAlignment = Alignment.Center,
            ) { Text("Share latest drive log", color = c.onAction, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
            // Crashes are kept on this phone only; the driver decides whether to share them.
            val crash = remember { CrashLog.file(ctx).takeIf { it.exists() } }
            Text(
                if (crash == null) "Crash log: none. Nothing has crashed on this phone."
                else "Crash log: ${crash.length() / 1000} KB, kept on this phone only.",
                color = c.textMuted, fontSize = 13.sp,
            )
            if (crash != null) Box(
                Modifier.fillMaxWidth().heightIn(min = 48.dp).background(c.surfaceLine, RoundedCornerShape(12.dp))
                    .clickable { shareFile(ctx, crash, "text/plain", "Share crash log") },
                contentAlignment = Alignment.Center,
            ) { Text("Share crash log", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
        }
        Section("About") {
            Text("DriveMate $VERSION, engine ${Engine.version}. Our own GPS, routing, guidance and map, offline.", color = c.text, fontSize = 14.sp)
            if (v.tomtomKey.isNotBlank()) Text("Live traffic © TomTom.", color = c.textMuted, fontSize = 13.sp)
            Text(
                "Map data © OpenStreetMap contributors. Contains OS data © Crown copyright and database right.",
                color = c.textMuted, fontSize = 13.sp,
            )
        }
    } else SettingsPage("Settings", high, onBack) {
        val c = LocalDmColors.current
        Section("Display & Layout", Glyph.Screen, Brand.Cobalt) {
            Row(Modifier.selectableGroup(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for (t in listOf(ThemeChoice.Auto, ThemeChoice.Day, ThemeChoice.Night)) ThemeTile(t, v.theme == t, Modifier.weight(1f)) { onChange { it.copy(theme = t) } }
            }
            Text("Auto: Day map from sunrise to sunset where you are, Night Blue after dark.", color = c.textMuted, fontSize = 13.sp)
            Toggle("True black at night", v.blackNight) { on -> onChange { it.copy(blackNight = on) } }
            Toggle("Stronger colours in bright sun", v.sunTheme) { on -> onChange { it.copy(sunTheme = on) } }
            Toggle("Phone is on my right", v.sound(car).phoneOnRight) { on -> onChange { it.copy(cars = it.cars + (car.orEmpty() to it.sound(car).copy(phoneOnRight = on))) } }
            Text("Puts the driving buttons on its left, where your hand is." + if (car == null) "" else " For $car.", color = c.textMuted, fontSize = 13.sp)
        }
        Section("Voice & Alerts", Glyph.Sound, Brand.EmeraldDeep) {
            Toggle("Spoken directions", v.voice) { on -> onChange { it.copy(voice = on) } }
            Toggle("Speed camera warnings", v.cameraWarnings) { on -> onChange { it.copy(cameraWarnings = on) } }
            Toggle("Say very sharp bends", v.sayBends) { on -> onChange { it.copy(sayBends = on) } }
        }
        Section("Car & Sound", Glyph.Car, Brand.Violet) {
            val now = v.sound(car)
            fun set(s: CarSound) = onChange { it.copy(cars = it.cars + (car.orEmpty() to s)) }
            Text(if (car == null) "No car connected: this is for the phone by itself. Connect a car by Bluetooth to set that car." else "For $car, remembered for next time.",
                color = c.textMuted, fontSize = 14.sp)
            Choice(listOf(Output.Automatic to "Automatic", Output.PhoneSpeaker to "Phone speaker", Output.BluetoothMedia to "Bluetooth, like music", Output.BluetoothCall to "Bluetooth, like a phone call"),
                now.output) { set(now.copy(output = it, leadMs = null)) }
            Text("Like a phone call: for cars that only play directions over the radio that way.", color = c.textMuted, fontSize = 13.sp)
            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Wait before speaking", color = c.text, fontSize = 16.sp)
                    Text("%.1f seconds. More if the first word is cut off.".format(now.lead / 1000.0), color = c.textMuted, fontSize = 13.sp)
                }
                TextButton(enabled = now.lead > 0, onClick = { set(now.copy(leadMs = now.lead - 100)) }) { Text("Less", color = c.route) }
                TextButton(enabled = now.lead < CarSound.MAX_LEAD_MS, onClick = { set(now.copy(leadMs = now.lead + 100)) }) { Text("More", color = c.route) }
            }
            TextButton(onClick = onTrySound) { Text("Hear it", color = c.route) }
            Toggle("Pause podcasts while speaking", v.pausePodcasts) { on -> onChange { it.copy(pausePodcasts = on) } }
            Text("Music goes quieter instead.", color = c.textMuted, fontSize = 13.sp)
            Text("During a phone call", color = c.text, fontSize = 16.sp)
            Choice(listOf(InCalls.Silent to "Show only", InCalls.Vibrate to "Show and vibrate", InCalls.Speak to "Speak as usual"), v.inCalls) { x -> onChange { it.copy(inCalls = x) } }
            Toggle("Music buttons while driving", v.musicStrip) { on -> onChange { it.copy(musicStrip = on) }; if (on && !musicAllowed) onAllowMusic() }
            if (v.musicStrip && !musicAllowed) {
                Text("Android asks you to allow \"notification access\" for this. DriveMate uses it only for the name of what is playing and its buttons, and reads no notifications.",
                    color = c.textMuted, fontSize = 13.sp)
                TextButton(onClick = onAllowMusic) { Text("Allow it", color = c.route) }
            }
        }
        VehicleSection(v.vehicle) { x -> onChange { it.copy(vehicle = x) } }
        Section("Routes", Glyph.Route, Color(0xFFB45309)) {
            Toggle("Avoid motorways", v.avoidMotorways) { on -> onChange { it.copy(avoidMotorways = on) } }
            Toggle("Avoid tolls", v.avoidTolls) { on -> onChange { it.copy(avoidTolls = on) } }
            Toggle("Avoid ferries", v.avoidFerries) { on -> onChange { it.copy(avoidFerries = on) } }
        }
        Section("Places", Glyph.Pin, Brand.Cobalt) {
            SavedLine("Home", v.home?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(home = null) } }
            SavedLine("Work", v.work?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(work = null) } }
            if (v.recents.isNotEmpty()) {
                TextButton(onClick = { onChange { it.copy(recents = emptyList()) } }) { Text("Clear recent places", color = c.route) }
            }
        }
        Row(
            Modifier.fillMaxWidth().heightIn(min = 64.dp).clip(RoundedCornerShape(16.dp)).background(c.surface).clickable(role = Role.Button) { advanced = true }.padding(16.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Badge(Glyph.Cog, Color(0xFF475569))
            Column(Modifier.weight(1f)) {
                Text("Advanced", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
                Text("Maps and offline data, traffic keys, weather, dashcam, GPS check, drive logs", color = c.textMuted, fontSize = 14.sp)
            }
            GlyphIcon(Glyph.Chevron, c.textMuted, 20.dp)
        }
        Text("DriveMate $VERSION", color = c.textMuted, fontSize = 13.sp, modifier = Modifier.align(Alignment.CenterHorizontally).padding(vertical = 8.dp))
    }
}

/** This app's own version, with the number each test build has. */
private val VERSION = "${BuildConfig.VERSION_NAME} (${BuildConfig.VERSION_CODE})"

/** A page of cards that scrolls under its name, down to the bottom edge. */
@Composable
private fun SettingsPage(title: String, at: ScrollState, onBack: () -> Unit, cards: @Composable ColumnScope.() -> Unit) {
    val c = LocalDmColors.current
    Column(Modifier.fillMaxSize().background(c.ground).windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal))) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = onBack)
            Text(title, color = c.text, fontSize = 24.sp, fontWeight = FontWeight.Bold)
        }
        Box(Modifier.fillMaxWidth().height(1.dp).background(c.surfaceLine))
        Column(
            Modifier.verticalScroll(at).padding(horizontal = 16.dp, vertical = 14.dp)
                .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom)),
            verticalArrangement = Arrangement.spacedBy(14.dp), content = cards,
        )
    }
}

/** The coloured square with a picture that a card is found by. Beside its name, so TalkBack skips it. */
@Composable
private fun Badge(g: Glyph, colour: Color) =
    Box(Modifier.size(32.dp).background(colour, RoundedCornerShape(8.dp)), contentAlignment = Alignment.Center) { GlyphIcon(g, Color.White, 20.dp) }

private val AUTO = Brush.horizontalGradient(0f to Brand.Cobalt, 0.7f to Color(0xFF1B62D8), 1f to Brand.Cyan)

/** One look of the map, as a picture: the one chosen is full of its colour and has a thick edge. */
@Composable
private fun ThemeTile(t: ThemeChoice, on: Boolean, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    val shape = RoundedCornerShape(12.dp)
    val fill = when (t) {
        ThemeChoice.Auto -> if (on) AUTO else SolidColor(Brand.Cobalt.copy(alpha = 0.1f))
        ThemeChoice.Day -> SolidColor(if (on) Brand.Amber else Brand.Amber.copy(alpha = 0.1f))
        ThemeChoice.Night -> SolidColor(if (on) Brand.Sapphire else if (c.dark) c.ground else Brand.Sapphire.copy(alpha = 0.06f))
    }
    val ink = if (!on) c.text else if (t == ThemeChoice.Day) Brand.Slate else Color.White
    val picture = if (on) ink else when (t) { ThemeChoice.Auto -> c.route; ThemeChoice.Day -> c.caution; ThemeChoice.Night -> if (c.dark) c.text else Brand.Sapphire }
    Column(
        modifier.heightIn(min = 64.dp).then(if (on) Modifier.shadow(4.dp, shape) else Modifier).clip(shape).background(c.surface).background(fill, shape)
            .border(if (on) 3.dp else 1.dp, if (on) (if (c.dark) c.route else Brand.Sapphire) else c.surfaceLine, shape)
            .selectable(on, role = Role.RadioButton, onClick = onClick).padding(vertical = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(2.dp, Alignment.CenterVertically),
    ) {
        GlyphIcon(when (t) { ThemeChoice.Auto -> Glyph.SunMoon; ThemeChoice.Day -> Glyph.Sun; ThemeChoice.Night -> Glyph.Moon }, picture, 24.dp)
        Text(t.name, color = ink, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun Section(title: String, g: Glyph? = null, colour: Color = Color.Unspecified, content: @Composable () -> Unit) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            if (g != null) Badge(g, colour)
            Text(title, color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        }
        content()
    }
}

@Composable
private fun Toggle(label: String, on: Boolean, onToggle: (Boolean) -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onToggle(!on) },
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
        DmSwitch(on, onToggle)
    }
}

/** The switch on every screen. [onToggle] null: the row it is in is what is pressed. */
@Composable
internal fun DmSwitch(on: Boolean, onToggle: ((Boolean) -> Unit)?) {
    val c = LocalDmColors.current
    Switch(checked = on, onCheckedChange = onToggle, colors = SwitchDefaults.colors(checkedTrackColor = c.route, checkedThumbColor = c.onRoute, uncheckedTrackColor = c.ground, uncheckedThumbColor = c.textMuted, uncheckedBorderColor = c.textMuted))
}

/** One of a few, each on its own line. */
@Composable
internal fun <T> Choice(all: List<Pair<T, String>>, now: T, onPick: (T) -> Unit) {
    val c = LocalDmColors.current
    Column {
        for ((x, label) in all) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onPick(x) }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = x == now, onClick = null, colors = RadioButtonDefaults.colors(selectedColor = c.route, unselectedColor = c.textMuted))
            Text(label, color = c.text, fontSize = 16.sp, modifier = Modifier.padding(start = 10.dp))
        }
    }
}

@Composable
private fun SavedLine(label: String, value: String?, onClear: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(label, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
            Text(value ?: "Not set (set it from Home)", color = c.textMuted, fontSize = 14.sp)
        }
        if (value != null) TextButton(onClick = onClear) { Text("Clear", color = c.route) }
    }
}

/** TomTom's lanes against DriveMate's at real junctions; the result can be sent on. */
@Composable
private fun CompareLanes(run: suspend ((String) -> Unit) -> String) {
    val c = LocalDmColors.current
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    var said by remember { mutableStateOf<String?>(null) }
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text("Compare lanes", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        Text("Marks TomTom's lanes and DriveMate's at 117 real junctions. Takes about a minute: stay on this screen.", color = c.textMuted, fontSize = 14.sp)
        said?.let { Text(it, color = c.text, fontSize = 14.sp) }
        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            TextButton(enabled = !busy, onClick = {
                busy = true
                said = "Starting…"
                scope.launch {
                    said = try {
                        run { said = it }
                    } catch (e: java.io.IOException) {
                        "Stopped: " + (e.message ?: "no answer, check the signal")
                    } finally {
                        busy = false
                    }
                }
            }) { Text("Compare", color = c.route) }
            val done = said
            if (!busy && done != null) TextButton(onClick = {
                val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, done)
                context.startActivity(Intent.createChooser(send, "Send the result"))
            }) { Text("Send the result", color = c.route) }
        }
    }
}

/** One provider key: paste it, test it, remove it. Shown only as its last 4 characters. */
@Composable
private fun KeyRow(label: String, key: String, onSet: (String) -> Unit, test: suspend (String) -> String) {
    val c = LocalDmColors.current
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var status by androidx.compose.runtime.remember(key) { androidx.compose.runtime.mutableStateOf<String?>(null) }
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(label, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        Text(
            if (key.isBlank()) "Not set" else "Set · ending ${key.trim().takeLast(4)}",
            color = c.textMuted, fontSize = 14.sp,
        )
        status?.let { Text(it, color = if (it.endsWith("works") || it.startsWith("Works")) c.ok else c.alarm, fontSize = 14.sp) }
        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            TextButton(onClick = {
                val cm = context.getSystemService(android.content.ClipboardManager::class.java)
                val text = cm?.primaryClip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString()?.trim().orEmpty()
                if (text.isEmpty() || text.contains(' ') || text.length < 10) {
                    status = "Copy the key first (from the provider's developer page), then tap Paste"
                } else {
                    onSet(text)
                    status = "Pasted. Tap Test to check it."
                }
            }) { Text("Paste", color = c.route) }
            if (key.isNotBlank()) {
                TextButton(onClick = {
                    status = "Testing…"
                    scope.launch {
                        status = try {
                            kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) { test(key.trim()) }
                        } catch (e: java.io.IOException) {
                            e.message ?: "No answer: check the signal"
                        }
                    }
                }) { Text("Test", color = c.route) }
                TextButton(onClick = { onSet(""); status = null }) { Text("Remove", color = c.route) }
            }
        }
    }
}

/** Sends one drive log out through the system share sheet. */
private fun shareTrace(context: Context, file: File) = shareFile(context, file, "text/csv", "Share drive log")

/** Sends one file out through the system share sheet. */
internal fun shareFile(context: Context, file: File, mime: String, title: String) {
    val uri = FileProvider.getUriForFile(context, TraceRecorder.AUTHORITY, file)
    val send = Intent(Intent.ACTION_SEND).setType(mime).putExtra(Intent.EXTRA_STREAM, uri)
        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    context.startActivity(Intent.createChooser(send, title))
}

/** What is driven, with its size where that matters. */
@Composable
internal fun VehicleSection(v: com.drivemate.app.data.Vehicle, onChange: (com.drivemate.app.data.Vehicle) -> Unit) = Section("Your vehicle", Glyph.Car, Brand.Sapphire) {
    val c = LocalDmColors.current
    Choice(com.drivemate.app.data.VehicleKind.entries.map { it to it.label }, v.kind) { k -> if (k != v.kind) onChange(com.drivemate.app.data.Vehicle(k, clean = v.clean, avoidZones = v.avoidZones)) }
    if (v.kind.sized) {
        val text = com.drivemate.app.data.Vehicle.Companion
        Size("Height", text.metresText(v.heightM), { onChange(v.copy(heightM = step(v.heightM, -0.05, 1.5, 5.5))) }) { onChange(v.copy(heightM = step(v.heightM, 0.05, 1.5, 5.5))) }
        Size("Width", text.metresText(v.widthM), { onChange(v.copy(widthM = step(v.widthM, -0.05, 1.5, 3.5))) }) { onChange(v.copy(widthM = step(v.widthM, 0.05, 1.5, 3.5))) }
        Size("Length", text.metresText(v.lengthM), { onChange(v.copy(lengthM = step(v.lengthM, -0.5, 3.0, 25.0))) }) { onChange(v.copy(lengthM = step(v.lengthM, 0.5, 3.0, 25.0))) }
        Size("Weight, fully loaded", text.tonnesText(v.weightT), { onChange(v.copy(weightT = step(v.weightT, -0.5, 1.0, 44.0))) }) { onChange(v.copy(weightT = step(v.weightT, 0.5, 1.0, 44.0))) }
        Text("Routes keep off roads with a lower limit, and the speed limits shown are the ones for this vehicle. The map does not know every sign: the signs on the road come first.",
            color = c.textMuted, fontSize = 13.sp)
    }
    if (v.kind != com.drivemate.app.data.VehicleKind.Electric) {
        Toggle("Meets the clean air standard", v.clean) { on -> onChange(v.copy(clean = on)) }
        Text("Most petrol from 2006 and diesel from late 2015. Check yours on GOV.UK.", color = c.textMuted, fontSize = 13.sp)
    }
    Toggle("Keep out of paid zones", v.avoidZones) { on -> onChange(v.copy(avoidZones = on)) }
    Text("Prices looked up on 26 December 2026. Bradford's and Portsmouth's zones are not on our map yet.", color = c.textMuted, fontSize = 13.sp)
}

private fun step(now: Double, by: Double, least: Double, most: Double): Double = (Math.round((now + by) * 100) / 100.0).coerceIn(least, most)

@Composable
private fun Size(label: String, value: String, less: () -> Unit, more: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(label, color = c.text, fontSize = 16.sp)
            Text(value, color = c.textMuted, fontSize = 14.sp)
        }
        TextButton(onClick = less) { Text("Less", color = c.route) }
        TextButton(onClick = more) { Text("More", color = c.route) }
    }
}
