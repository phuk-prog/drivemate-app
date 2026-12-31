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
import androidx.compose.foundation.relocation.bringIntoViewRequester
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
import androidx.compose.runtime.collectAsState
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
import com.drivemate.app.voice.Fallback
import com.drivemate.app.voice.InCalls
import com.drivemate.app.voice.Output
import kotlinx.coroutines.launch
import android.content.Context
import android.content.Intent
import androidx.core.content.FileProvider
import java.io.File
import kotlin.math.roundToInt

/** The five parts of Settings. [about]: what is in it, under its name. */
enum class SettingsPart(val title: String, val about: String) {
    Display("Display & Layout", "Day and night, distance units, less movement, buttons by your hand"),
    Navigation("Navigation & Routing", "Your vehicle, what to avoid, Home and Work, electric range, live traffic"),
    Voice("Voice & Alerts", "All, brief or no directions, cameras, bends, weather, calls"),
    Car("Car & Sound", "Where directions come out, this car's own settings, music, parking, dashcam"),
    System("Offline Maps & System", "Maps on this phone, privacy, GPS, drive logs, about"),
}

/** One thing that can be looked for: [label] as it stands on its page, and other words people use for it. */
internal class SettingsEntry(val label: String, val part: SettingsPart, val advanced: Boolean, val words: String)

internal val SETTINGS_INDEX: List<SettingsEntry> = buildList {
    fun add(part: SettingsPart, advanced: Boolean, vararg e: Pair<String, String>) = e.forEach { (l, w) -> add(SettingsEntry(l, part, advanced, w)) }
    add(SettingsPart.Display, false, "Hide pop-ups while driving" to "do not disturb notifications calls messages whatsapp cover banner quiet focus", "Day, night or auto" to "theme dark light colour color map look", "Distance units" to "miles kilometres kilometers km mi metres yards imperial metric",
        "How much on the screen" to "simple standard everything calm buttons clutter driving layout", "Bigger and simpler at a turn" to "larger arrow near junction buttons hide", "How the map lies" to "2d 3d flat tilt north up heading view compass orientation", "Map layers" to "traffic buildings 3d hills terrain cameras satellite overlay immersive lights bridges", "Your vehicle on the map" to "icon arrow car van motorbike model", "Speed on the screen" to "speedometer limit sign hide show", "Phone is on my right" to "buttons left hand side layout passenger mirror")
    add(SettingsPart.Display, true, "True black at night" to "amoled oled dark battery", "Stronger colours in bright sun" to "sunlight glare contrast", "Less movement of the map" to "motion sickness reduce animation tilt 3d calm")
    add(SettingsPart.Navigation, false, "Your vehicle" to "car van lorry truck caravan motorbike motorcycle height width weight length limit", "Avoid" to "motorways tolls ferries avoid charge unpaved gravel dirt track rough difficult hard junctions right turns easy", "Home and Work" to "places address recent saved favourites favorites")
    add(SettingsPart.Navigation, true, "Which way is picked first" to "shortest fastest quickest distance eco economy fuel petrol diesel", "New routes" to "reroute rerouting wrong turn automatic manual ask", "Faster ways" to "traffic offer save minutes", "Electric range" to "ev battery charge charging reserve plug connector ccs chademo kwh stops plan", "Live traffic keys" to "tomtom here api key online traffic national highways closures",
        "Free traffic news: London" to "tfl crash closure", "Reports shared with other drivers" to "community crowd police hazard server share report", "Saved addresses" to "house number pin", "Average speed" to "section camera", "Arrival times" to "eta learn pace")
    add(SettingsPart.Voice, false, "Time to react" to "earlier sooner later early calls timing slow", "Say less on roads I know" to "familiar known quiet learn usual roads", "Spoken directions" to "voice mute all brief speech guidance quiet talk alerts only warnings", "Whose voice" to "speaker accent voice pack choice male female", "Warnings to leave out" to "alerts traffic jam queue crash roadworks speed bump lower limit level crossing railway red light camera school pedestrian zebra chicane narrow rumble ford cattle grid steep hill bridge animals height width weight tomtom differ", "How loud" to "volume louder softer quieter voice", "Too fast" to "speeding warning threshold over limit chime", "Speed camera warnings" to "alert enforcement", "Where directions come out" to "output speaker bluetooth sound")
    add(SettingsPart.Voice, true, "Say very sharp bends" to "hairpin corner curve", "Weather on the way" to "ice snow wind rain fog forecast", "Remind me to take a break" to "rest tired sleepy pause two hours", "During a phone call" to "call vibrate silent")
    add(SettingsPart.Car, false, "Navigation voice output" to "speaker bluetooth android auto handset hands-free sound audio car directions test hear", "Music" to "podcast pause spotify buttons quieter duck")
    add(SettingsPart.Car, true, "Wait before speaking" to "delay cut off first word lead", "When it is not connected" to "fallback disconnect", "Where you park" to "parking car find remember bluetooth", "Ask when this car connects" to "start open automatically bluetooth", "Dashcam" to "video camera record film")
    add(SettingsPart.System, false, "Maps on this phone" to "download offline update region storage space delete", "Only on Wi-Fi" to "mobile data download cellular", "Privacy" to "data online offline delete export consent private")
    add(SettingsPart.System, true, "GPS check" to "location satellites accuracy signal", "Drive logs" to "record replay gpx trace crash share test", "About" to "version licence credits openstreetmap")
}

/** Every word typed must begin a word of the setting's name, its part or its other names. */
internal fun findSettings(text: String): List<SettingsEntry> {
    val typed = text.lowercase().split(Regex("[^a-z0-9]+")).filter { it.isNotEmpty() }
    if (typed.isEmpty()) return emptyList()
    fun words(t: String) = t.lowercase().split(Regex("[^a-z0-9]+"))
    return SETTINGS_INDEX.mapNotNull { e ->
        val name = words(e.label)
        val rest = words(e.words) + words(e.part.title)
        if (typed.all { t -> (name + rest).any { it.startsWith(t) } }) e to typed.count { t -> name.any { it.startsWith(t) } } else null
    }.sortedByDescending { it.second }.map { it.first }
}

/** Simple, Standard or Everything. */
@Composable
internal fun StyleChoice(v: Settings.Values, onChange: ((Settings.Values) -> Settings.Values) -> Unit) = Column {
    Choice(com.drivemate.app.data.ScreenStyle.entries.map { it to it.label }, v.screenStyle) { x -> onChange { x.on(it) } }
    Text(v.screenStyle.about, color = LocalDmColors.current.textMuted, fontSize = 15.sp)
}

/** The name of the setting that was looked for: its card comes into view with a thick edge. */
private val LocalSought = androidx.compose.runtime.compositionLocalOf<String?> { null }

/**
 * Settings: five parts, each a page of the usual ones with the rare ones folded away under Advanced, and a search over all of them.
 * What the driver sets is kept at once. Only when standing still, or for a passenger.
 */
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
    /** Android lets DriveMate turn Do Not Disturb on; and where to allow it. */
    quietAllowed: Boolean = true,
    onAllowQuiet: () -> Unit = {},
    onTrySound: () -> Unit = {},
    /** The voices on this phone: Android's name and words for it. */
    speakers: List<Pair<String, String>> = emptyList(),
    /** Which outputs can be used now, and where directions come out at this moment, in words. */
    canPlay: (Output) -> Boolean = { true }, playsAt: () -> String = { "" },
    /** Turn on or off that this car asks to open DriveMate; may have to ask Android first. */
    onAskWhenConnected: (String, Boolean) -> Unit = { _, _ -> },
    onReplay: () -> Unit = {},
    /** How right the arrival times were, in words. */
    arrivals: List<String> = emptyList(),
    dashcamCard: @Composable () -> Unit = {},
    privacyCard: @Composable () -> Unit = {},
    /** Open on this part: it was left from there. With [startAdvanced] its rare ones are unfolded. */
    start: SettingsPart? = null, startAdvanced: Boolean = false,
    /** The car is moving. */
    moving: Boolean = false,
    onPart: (SettingsPart?) -> Unit = {},
    /** Forgets the turns learned for saying less; null: none are kept. */
    onForgetTurns: (() -> Unit)? = null,
    /** Opens Android's page for notifications; null: they are on. */
    onNotices: (() -> Unit)? = null,
    onBack: () -> Unit,
) {
    var part by rememberSaveable { mutableStateOf(start) }
    var advanced by rememberSaveable { mutableStateOf(startAdvanced) }
    var typed by rememberSaveable { mutableStateOf("") }
    var sought by remember { mutableStateOf<String?>(null) }
    val passenger by com.drivemate.app.data.Passenger.on.collectAsState()
    fun open(p: SettingsPart?, rare: Boolean = false, label: String? = null) { part = p; advanced = rare; sought = label; onPart(p) }
    val places = SettingsPart.entries.associateWith { rememberScrollState() }
    val first = rememberScrollState()
    BackHandler(enabled = part != null) { open(null) }
    if (moving && !passenger) return SettingsPage("Settings", first, onBack) {
        val c = LocalDmColors.current
        Section("For when you are parked") {
            Text("Settings take a look and a think. Stop somewhere safe first.", color = c.text, fontSize = 16.sp)
            TextButton(onClick = { com.drivemate.app.data.Passenger.set(true) }) { Text("I am a passenger", color = c.route, fontSize = 16.sp) }
        }
    }
    val p = part
    if (p == null) return SettingsPage("Settings", first, onBack) {
        val c = LocalDmColors.current
        androidx.compose.material3.OutlinedTextField(typed, { typed = it.take(40) }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Find a setting") },
            leadingIcon = { GlyphIcon(Glyph.Search, c.textMuted, 20.dp) },
            trailingIcon = if (typed.isEmpty()) null else ({ RoundButton(Glyph.Close, "Clear the search", 48.dp) { typed = "" } }))
        if (typed.isNotBlank()) {
            val found = findSettings(typed)
            if (found.isEmpty()) Text("Nothing by that name. Try another word.", color = c.textMuted, fontSize = 15.sp)
            for (e in found) PartRow(e.label, e.part.title + if (e.advanced) ", under Advanced" else "", null, Color.Unspecified) { open(e.part, e.advanced, e.label) }
        } else for (x in SettingsPart.entries) {
            val (g, colour) = x.look()
            PartRow(x.title, x.about, g, colour) { open(x) }
        }
        Text("DriveMate $VERSION", color = c.textMuted, fontSize = 15.sp, modifier = Modifier.align(Alignment.CenterHorizontally).padding(vertical = 8.dp))
    }
    androidx.compose.runtime.CompositionLocalProvider(LocalSought provides sought) {
        SettingsPage(p.title, places.getValue(p), { open(null) }) {
            val c = LocalDmColors.current
            when (p) {
                SettingsPart.Display -> {
                    Section("Day, night or auto", Glyph.Screen, Brand.Cobalt) {
                        Row(Modifier.selectableGroup(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            for (t in listOf(ThemeChoice.Auto, ThemeChoice.Day, ThemeChoice.Night)) ThemeTile(t, v.theme == t, Modifier.weight(1f)) { onChange { it.copy(theme = t) } }
                        }
                        Text("Auto: Day map from sunrise to sunset where you are, Night Blue after dark.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Distance units", Glyph.Route, Brand.Cobalt) {
                        Choice(listOf(false to "Miles and yards", true to "Kilometres and metres"), v.kilometres) { x -> onChange { it.copy(kilometres = x) } }
                        Text("On the screen, in the voice and in the car. Speeds stay in miles an hour, as on the signs.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("How much on the screen", Glyph.Screen, Brand.Cobalt) { StyleChoice(v, onChange) }
                    Section("How the map lies", Glyph.Recentre, Brand.Cobalt) {
                        Choice(com.drivemate.app.data.MapView.entries.map { it to it.label }, v.mapView) { x -> onChange { it.copy(mapView = x) } }
                        Text("On this phone while driving. A tap on the compass goes to the next one.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Map layers", Glyph.Layers, Brand.Cobalt) { LayerToggles(v, onChange) }
                    Section("Your vehicle on the map", Glyph.Car, Brand.Cobalt) {
                        Choice(com.drivemate.app.data.CarIcon.entries.map { it to it.label }, v.carIcon) { x -> onChange { it.copy(carIcon = x) } }
                    }
                    Section("Speed on the screen", Glyph.Screen, Brand.Cobalt) {
                        Toggle("Show my speed", v.showSpeed) { on -> onChange { it.copy(showSpeed = on) } }
                        Toggle("Show the speed limit", v.showLimit) { on -> onChange { it.copy(showLimit = on) } }
                    }
                    Section("Hide pop-ups while driving", untitled = true) {
                        Toggle("Hide pop-ups while driving", v.quietDrive) { on -> onChange { it.copy(quietDrive = on) }; if (on && !quietAllowed) onAllowQuiet() }
                        Text("Calls and messages come up over the turn card. This turns on your phone's Do Not Disturb until you arrive. Who can still ring you is set in Android.", color = c.textMuted, fontSize = 15.sp)
                        if (v.quietDrive && !quietAllowed) {
                            Text("Android asks you to allow \"Do Not Disturb access\" for this.", color = c.textMuted, fontSize = 15.sp)
                            TextButton(onClick = onAllowQuiet) { Text("Allow it", color = c.route) }
                        }
                    }
                    Section("Bigger and simpler at a turn", untitled = true) {
                        Toggle("Bigger and simpler at a turn", v.nearTurn) { on -> onChange { it.copy(nearTurn = on) } }
                        Text("The turn gets larger as you reach it, and what is not about it goes. Far from a turn its card is small, for more map.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Phone is on my right", untitled = true) {
                        Toggle("Phone is on my right", v.sound(car).phoneOnRight) { on -> onChange { it.copy(cars = it.cars + (car.orEmpty() to it.sound(car).copy(phoneOnRight = on))) } }
                        Text("Puts the driving buttons on its left, where your hand is." + if (car == null) "" else " For $car.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Advanced(advanced, { advanced = !advanced }) {
                        Section("True black at night", untitled = true) { Toggle("True black at night", v.blackNight) { on -> onChange { it.copy(blackNight = on) } } }
                        Section("Stronger colours in bright sun", untitled = true) { Toggle("Stronger colours in bright sun", v.sunTheme) { on -> onChange { it.copy(sunTheme = on) } } }
                        Section("Less movement of the map", untitled = true) {
                            Toggle("Less movement of the map", v.calmMap) { on -> onChange { it.copy(calmMap = on) } }
                            Text("One tilt all the way and slower zooming. Also on when Android's animations are off.", color = c.textMuted, fontSize = 15.sp)
                        }
                    }
                }
                SettingsPart.Navigation -> {
                    VehicleSection(v.vehicle) { x -> onChange { it.copy(vehicle = x) } }
                    Section("Avoid", Glyph.Route, Color(0xFFB45309)) {
                        Toggle("Avoid motorways", v.avoidMotorways) { on -> onChange { it.copy(avoidMotorways = on) } }
                        Toggle("Avoid tolls", v.avoidTolls) { on -> onChange { it.copy(avoidTolls = on) } }
                        Toggle("Avoid ferries", v.avoidFerries) { on -> onChange { it.copy(avoidFerries = on) } }
                        Toggle("Avoid unpaved roads", v.avoidUnpaved) { on -> onChange { it.copy(avoidUnpaved = on) } }
                        Toggle("Avoid difficult junctions", v.avoidHard) { on -> onChange { it.copy(avoidHard = on) } }
                        if (v.avoidHard) Text("Of the ways found, one with fewer right turns over a main road without traffic lights comes first, if it is not much slower. A new route while you drive is still the quickest.", color = c.textMuted, fontSize = 15.sp)
                        Text("Used only where there is no other way. With unpaved roads avoided, a route to a place on a track ends at the last paved road. Limits and bans for your vehicle are not a choice: they always count.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Home and Work", Glyph.Pin, Brand.Cobalt) {
                        SavedLine("Home", v.home?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(home = null) } }
                        SavedLine("Work", v.work?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(work = null) } }
                        for (p in v.favourites) SavedLine("Favourite", p.name + if (p.area.isNotEmpty()) ", ${p.area}" else "") { onChange { it.copy(favourites = it.favourites - p) } }
                        if (v.recents.isNotEmpty()) {
                            TextButton(onClick = { onChange { it.copy(recents = emptyList()) } }) { Text("Clear recent places", color = c.route) }
                        }
                    }
                    Advanced(advanced, { advanced = !advanced }) {
                        Section("Which way is picked first") {
                            Choice(com.drivemate.app.data.RouteGoal.entries.map { it to it.label }, v.goal) { x -> onChange { it.copy(goal = x) } }
                            Text("The shortest and the thriftiest are looked for road by road, among ways that take no more than two fifths longer, and ten minutes. The fuel is worked out from speed, bends, hills and the kind of vehicle: an estimate to choose by, not litres. For a very long trip it can be too much to look at: then you get the quickest, and it says so.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("New routes") {
                            Choice(com.drivemate.app.data.Rerouting.entries.map { it to it.label }, v.rerouting) { x -> onChange { it.copy(rerouting = x) } }
                            Text(if (v.rerouting == com.drivemate.app.data.Rerouting.Manual) "After a wrong turn you press New route from here, or go back to the route yourself. Only a way round a closed road is offered."
                                else "After a wrong turn there is a new route at once.", color = c.textMuted, fontSize = 15.sp)
                        }
                        if (v.rerouting != com.drivemate.app.data.Rerouting.Manual) Section("Faster ways") {
                            Choice(listOf(3 to "One that saves 3 minutes", 5 to "One that saves 5 minutes", 10 to "One that saves 10 minutes", 0 to "Only round a closed road"), v.fasterFromMin) { x -> onChange { it.copy(fasterFromMin = x) } }
                            Text("Needs live traffic. On a long trip it has to save 5% as well. Above you choose whether it is taken or offered.", color = c.textMuted, fontSize = 15.sp)
                        }
                        EvSection(v.ev) { x -> onChange { it.copy(ev = x) } }
                        Section("Live traffic keys") {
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
                            Text("Free, for \"Road and Lane Closures\". Closed motorways and big A roads in England, with or without a TomTom key. Where you go is not sent.", color = c.textMuted, fontSize = 15.sp)
                            if (v.highwaysKey.isNotBlank()) Text("Powered by National Highways' Transport Data Feeds.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Free traffic news: London") {
                            Toggle("Crashes and closed roads in London", v.londonNews) { on -> onChange { it.copy(londonNews = on) } }
                            Text("No key needed. The list for all of London is fetched, so nobody learns where you go. With a TomTom key, TomTom's news is used instead.", color = c.textMuted, fontSize = 15.sp)
                            if (v.londonNews) Text("Powered by TfL Open Data. Contains OS data © Crown copyright and database rights.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Reports shared with other drivers") {
                            Toggle("Share reports", v.shareReports) { on -> onChange { it.copy(shareReports = on) } }
                            Text("What you report goes to other drivers on the same server, and you are warned of theirs. The server gets what, where, which way and when, and about where you are, to some ten miles. Not your name, and never your route.", color = c.textMuted, fontSize = 15.sp)
                            if (v.shareReports) {
                                var address by androidx.compose.runtime.remember(v.reportsServer) { androidx.compose.runtime.mutableStateOf(v.reportsServer) }
                                androidx.compose.material3.OutlinedTextField(address, { address = it.take(200) }, singleLine = true, modifier = Modifier.fillMaxWidth(), label = { Text("Address of the server") }, placeholder = { Text("https://") })
                                val ok = com.drivemate.app.online.SharedReports.address(address)
                                if (address.isNotBlank() && ok == null) Text("That is not an https address.", color = c.alarm, fontSize = 15.sp)
                                if (address.trim() != v.reportsServer && (ok != null || address.isBlank())) TextButton(onClick = { onChange { it.copy(reportsServer = ok.orEmpty()) } }) { Text("Use this address", color = c.route) }
                                if (v.reportsServer.isBlank()) Text("There is no server yet: nothing is shared until its address is here.", color = c.textMuted, fontSize = 15.sp)
                            }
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
                    }
                }
                SettingsPart.Voice -> {
                    Section("Spoken directions", Glyph.Sound, Brand.EmeraldDeep) {
                        val now = if (!v.voice) 2 else if (v.alertsOnly) 3 else if (v.brief) 1 else 0
                        Choice(listOf(0 to "All", 1 to "Brief", 3 to "Alerts only", 2 to "Mute"), now) { x -> onChange { if (x == 2) it.copy(voice = false) else it.copy(voice = true, brief = x == 1, alertsOnly = x == 3) } }
                        Text(when (now) {
                            0 -> "Everything: early calls, lanes, lower limits and long stretches."
                            1 -> "One call to get ready and one at the turn, with the lanes, cameras, queues and closed roads. The rest is on the screen."
                            3 -> "No directions. Cameras, lower limits, sharp bends, queues and closed roads are said, and messages about the trip."
                            else -> "Nothing is said and nothing chimes, warnings too. All of it stays on the screen."
                        }, color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Time to react", Glyph.Clock, Brand.EmeraldDeep) {
                        Choice(com.drivemate.app.data.Reaction.entries.map { it to it.label }, v.reaction) { x -> onChange { it.copy(reaction = x) } }
                        Text("Moves every call, sound, lane and warning together. They still go by your speed and the road. Less never leaves too little time to brake gently.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Say less on roads I know", untitled = true) {
                        Toggle("Say less on roads I know", v.knownRoads) { on -> onChange { it.copy(knownRoads = on) } }
                        Text("A turn you have made on ${com.drivemate.app.data.KnownTurns.ENOUGH} different days gets one call, at the turn. Warnings are always said. The turns are kept on this phone only, as numbers without places or times.", color = c.textMuted, fontSize = 15.sp)
                        if (onForgetTurns != null) TextButton(onClick = onForgetTurns) { Text("Forget the turns I know", color = c.route) }
                    }
                    Section("Sound before a turn", untitled = true) {
                        Toggle("Sound before a turn", v.turnSound) { on -> onChange { it.copy(turnSound = on) } }
                        Text("Two soft notes just before the last call for a turn. Two firm ones before a camera, a closed road, a low bridge, a very sharp bend or the wrong way.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("How loud", Glyph.Sound, Brand.EmeraldDeep) {
                        Choice(listOf(100 to "Full", 70 to "Softer", 40 to "Softest"), v.voiceVolume) { x -> onChange { it.copy(voiceVolume = x) } }
                        Text("Full is as loud as the phone or the car is turned up.", color = c.textMuted, fontSize = 15.sp)
                        TextButton(onClick = onTrySound) { Text("Hear how loud it is", color = c.route) }
                    }
                    if (speakers.size > 1) Section("Whose voice", Glyph.Person, Brand.EmeraldDeep) {
                        Choice(listOf("" to "The phone's own choice") + speakers, v.speaker) { x -> onChange { it.copy(speaker = x) } }
                        Text("The English voices on this phone. More of them are in Android's settings, under Text-to-speech.", color = c.textMuted, fontSize = 15.sp)
                        TextButton(onClick = onTrySound) { Text("Hear it", color = c.route) }
                    }
                    Section("Warnings to leave out", Glyph.Alert, Brand.Coral) {
                        for (a in com.drivemate.app.data.Alert.entries.filter { it != com.drivemate.app.data.Alert.MapsDiffer }) Toggle(a.label, a !in v.quiet) { on -> onChange { it.copy(quiet = if (on) it.quiet - a else it.quiet + a) } }
                        Text("What is off is neither said nor shown. Closed roads always are.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Too fast", Glyph.Screen, Brand.Coral) {
                        Choice(com.drivemate.app.data.SpeedWarning.entries.map { it to it.label }, v.speedWarning) { x -> onChange { it.copy(speedWarning = x) } }
                        Text("Your speed turns red, with one chime unless directions are muted. The limit on the sign is still the law.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Section("Speed camera warnings", untitled = true) {
                        Toggle("Speed camera warnings", v.cameraWarnings) { on -> onChange { it.copy(cameraWarnings = on) } }
                        Text("Fixed cameras and average-speed sections that are on the map. There can be others.", color = c.textMuted, fontSize = 15.sp)
                    }
                    PartRow("Where directions come out", "Now: ${v.sound(car).output.label}. In Car & Sound", Glyph.Car, Brand.Violet) { open(SettingsPart.Car, false, "Navigation voice output") }
                    Advanced(advanced, { advanced = !advanced }) {
                        Section("Turn by what you can see", untitled = true) {
                            Toggle("Turn by what you can see", v.landmarks) { on -> onChange { it.copy(landmarks = on) } }
                            Text("\"After the petrol station\" or \"after the church, turn left\", where one is just before the turn. Never a name or a brand. Traffic lights and level crossings are always used. Not with Brief. From the next drive.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Say very sharp bends", untitled = true) {
                            Toggle("Say very sharp bends", v.sayBends) { on -> onChange { it.copy(sayBends = on) } }
                            Text("Not with Brief. They are always on the screen.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Remind me to take a break", untitled = true) {
                            Toggle("Remind me to take a break", v.breakReminder) { on -> onChange { it.copy(breakReminder = on) } }
                            Text("After two hours of driving, as the Highway Code says: stop for 15 minutes. A stop of 15 minutes starts the time again.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Warn me of a low sun", untitled = true) {
                            Toggle("Warn me of a low sun", v.sunWarnings) { on -> onChange { it.copy(sunWarnings = on) } }
                            Text("When your route runs into it for a mile or more. Worked out on this phone; clouds and hills are not known.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Remind me to pay", untitled = true) {
                            Toggle("Remind me to pay", v.payReminders) { on -> onChange { it.copy(payReminders = on) } }
                            Text("After a drive with a route through a crossing or zone that you pay for later, such as Dartford, the Mersey Gateway, the Tyne Tunnels, London or a clean air zone. And again on the last day. DriveMate cannot see whether you have paid.", color = c.textMuted, fontSize = 14.sp)
                            if (v.payReminders && onNotices != null) {
                                Text("Notifications are off for DriveMate. Until they are on, you see it only on the screen before your next drive.", color = c.text, fontSize = 15.sp)
                                TextButton(onClick = onNotices) { Text("Turn notifications on", color = c.route) }
                            }
                        }
                        Section("During a phone call") {
                            Choice(listOf(InCalls.Silent to "Show only", InCalls.Vibrate to "Show and vibrate", InCalls.Speak to "Speak as usual"), v.inCalls) { x -> onChange { it.copy(inCalls = x) } }
                        }
                        Section("Weather on the way") {
                            Toggle("Warn about ice, snow, wind, rain and fog", v.weather) { on -> onChange { it.copy(weather = on) } }
                            Text("Needs a signal. Places along your route are sent to Open-Meteo, rounded to about two miles, and nothing about you. It is a forecast, not the state of the road.", color = c.textMuted, fontSize = 15.sp)
                            if (v.weather) Text("Weather data by Open-Meteo.com, CC BY 4.0", color = c.textMuted, fontSize = 15.sp)
                        }
                    }
                }
                SettingsPart.Car -> {
                    val now = v.sound(car)
                    fun set(s: CarSound) = onChange { it.copy(cars = it.cars + (car.orEmpty() to s)) }
                    Section("Navigation voice output", Glyph.Sound, Brand.Violet) {
                        Text(if (car == null) "No car connected: this is for the phone by itself. Connect a car by Bluetooth to set that car." else "For $car, remembered for next time.",
                            color = c.textMuted, fontSize = 14.sp)
                        // One that is not connected cannot be picked, unless it is the one picked already.
                        val can = Output.entries.associateWith(canPlay)
                        Choice(Output.entries.map { it to it.label }, now.output, enabled = { can.getValue(it) || it == now.output }, note = { if (can.getValue(it)) "" else "Not connected" }) { set(now.copy(output = it, leadMs = null)) }
                        Text("Like a phone call: for cars that only play directions over the radio that way.", color = c.textMuted, fontSize = 15.sp)
                        val at = playsAt()
                        if (at.isNotEmpty()) Text("Plays at the moment: $at", color = c.text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                        TextButton(onClick = onTrySound) { Text("Hear it", color = c.route) }
                    }
                    Section("Music", Glyph.Play, Brand.EmeraldDeep) {
                        Toggle("Pause podcasts while speaking", v.pausePodcasts) { on -> onChange { it.copy(pausePodcasts = on) } }
                        Text("Music goes quieter instead.", color = c.textMuted, fontSize = 15.sp)
                        Toggle("Music buttons while driving", v.musicStrip) { on -> onChange { it.copy(musicStrip = on) }; if (on && !musicAllowed) onAllowMusic() }
                        if (v.musicStrip) Text("With more than one music app open, tap the picture to change to the next.", color = c.textMuted, fontSize = 15.sp)
                        if (v.musicStrip && !musicAllowed) {
                            Text("Android asks you to allow \"notification access\" for this. DriveMate uses it only for the name of what is playing and its buttons, and reads no notifications.",
                                color = c.textMuted, fontSize = 15.sp)
                            TextButton(onClick = onAllowMusic) { Text("Allow it", color = c.route) }
                        }
                    }
                    Advanced(advanced, { advanced = !advanced }) {
                        Section("Wait before speaking") {
                            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
                                Text("%.1f seconds. More if the first word is cut off.".format(now.lead / 1000.0), color = c.textMuted, fontSize = 14.sp, modifier = Modifier.weight(1f))
                                TextButton(enabled = now.lead > 0, onClick = { set(now.copy(leadMs = now.lead - 100)) }) { Text("Less", color = c.route) }
                                TextButton(enabled = now.lead < CarSound.MAX_LEAD_MS, onClick = { set(now.copy(leadMs = now.lead + 100)) }) { Text("More", color = c.route) }
                            }
                        }
                        Section("When it is not connected") {
                            Text("What to do when the output picked above has gone.", color = c.textMuted, fontSize = 15.sp)
                            Choice(Fallback.entries.map { it to it.label }, now.fallback) { set(now.copy(fallback = it)) }
                        }
                        if (car != null) Section("Ask when this car connects") {
                            Toggle("Ask to open DriveMate when $car connects", car in v.askWhenConnected) { on -> onAskWhenConnected(car, on) }
                            Text("A notification to tap. Nothing starts by itself. Android asks for the \"nearby devices\" permission to know which car it is.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Section("Where you park") {
                            Toggle("Remember it at the end of a drive", v.rememberCar) { on -> onChange { it.copy(rememberCar = on) } }
                            Toggle("And when the car's Bluetooth goes", v.parkOnDisconnect) { on -> onChange { it.copy(parkOnDisconnect = on) } }
                            Text("Only when GPS is sure of the place and the car stands still. On this phone only.", color = c.textMuted, fontSize = 15.sp)
                        }
                        Sought("Dashcam") { dashcamCard() }
                    }
                }
                SettingsPart.System -> {
                    Sought("Maps on this phone") { Column(verticalArrangement = Arrangement.spacedBy(14.dp)) { offlineCard(); mapsCard() } }
                    Section("Only on Wi-Fi", untitled = true) {
                        Toggle("Only on Wi-Fi", v.wifiOnly) { on -> onChange { it.copy(wifiOnly = on) } }
                        Text("Map and routing downloads start only on Wi-Fi. One that is under way when Wi-Fi goes can carry on over mobile data: tap Stop.", color = c.textMuted, fontSize = 15.sp)
                    }
                    Sought("Privacy") { Column(verticalArrangement = Arrangement.spacedBy(14.dp)) { privacyCard() } }
                    Advanced(advanced, { advanced = !advanced }) {
                        Sought("GPS check") { gpsCard() }
                        Section("Drive logs") {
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
                            Text(mapLine, color = c.textMuted, fontSize = 15.sp)
                            Toggle("Record drives on this phone", v.recordDrives) { on -> onChange { it.copy(recordDrives = on) } }
                            Text("Where you were, what was shown and said, and how the phone did. Never sent anywhere. The last ten drives, for two weeks.", color = c.textMuted, fontSize = 15.sp)
                            TextButton(onClick = onReplay) { Text("Look at recorded drives", color = c.route, fontSize = 16.sp) }
                            val ctx = LocalContext.current
                            val scope = androidx.compose.runtime.rememberCoroutineScope()
                            val latest = remember { TraceRecorder.latest(File(ctx.filesDir, TraceRecorder.DIR)) }
                            Text(if (latest == null) "No drive log yet." else "Latest: ${latest.name}", color = c.textMuted, fontSize = 15.sp)
                            if (latest != null) Box(
                                Modifier.fillMaxWidth().heightIn(min = 48.dp).background(c.action, RoundedCornerShape(12.dp))
                                    .clickable { shareTrace(ctx, latest) },
                                contentAlignment = Alignment.Center,
                            ) { Text("Share latest drive log", color = c.onAction, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
                            if (latest != null) {
                                TextButton(onClick = { scope.launch { com.drivemate.app.location.Gpx.of(latest)?.let { shareFile(ctx, it, "application/gpx+xml", "Share the track") } } }) { Text("Share it as a GPX track", color = c.route, fontSize = 16.sp) }
                                Text("A log and a track show where you were, to the metre. They go only where you send them.", color = c.textMuted, fontSize = 15.sp)
                            }
                            // Crashes are kept on this phone only; the driver decides whether to share them.
                            val crash = remember { CrashLog.file(ctx).takeIf { it.exists() } }
                            Text(
                                if (crash == null) "Crash log: none. Nothing has crashed on this phone."
                                else "Crash log: ${crash.length() / 1000} KB, kept on this phone only.",
                                color = c.textMuted, fontSize = 15.sp,
                            )
                            if (crash != null) Box(
                                Modifier.fillMaxWidth().heightIn(min = 48.dp).background(c.surfaceLine, RoundedCornerShape(12.dp))
                                    .clickable { shareFile(ctx, crash, "text/plain", "Share crash log") },
                                contentAlignment = Alignment.Center,
                            ) { Text("Share crash log", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
                        }
                        Section("About") {
                            Text("DriveMate $VERSION, engine ${Engine.version}. Our own GPS, routing, guidance and map, offline.", color = c.text, fontSize = 14.sp)
                            if (v.tomtomKey.isNotBlank()) Text("Live traffic © TomTom.", color = c.textMuted, fontSize = 15.sp)
                            Text(
                                "Map data © OpenStreetMap contributors. Contains OS data © Crown copyright and database right.",
                                color = c.textMuted, fontSize = 15.sp,
                            )
                        }
                    }
                }
            }
        }
    }
}

private fun SettingsPart.look(): Pair<Glyph, Color> = when (this) {
    SettingsPart.Display -> Glyph.Screen to Brand.Cobalt
    SettingsPart.Navigation -> Glyph.Route to Color(0xFFB45309)
    SettingsPart.Voice -> Glyph.Sound to Brand.EmeraldDeep
    SettingsPart.Car -> Glyph.Car to Brand.Violet
    SettingsPart.System -> Glyph.Cog to Color(0xFF475569)
}

/** The rare ones of a part, folded away. */
@Composable
private fun Advanced(open: Boolean, onToggle: () -> Unit, cards: @Composable () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 56.dp).clip(RoundedCornerShape(16.dp)).background(c.surface).clickable(role = Role.Button, onClickLabel = if (open) "Fold away" else "Show", onClick = onToggle).padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text("Advanced", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f))
        Text(if (open) "Hide" else "Show", color = c.route, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    }
    if (open) Column(verticalArrangement = Arrangement.spacedBy(14.dp)) { cards() }
}

/** A row that opens something. */
@Composable
private fun PartRow(title: String, about: String, g: Glyph?, colour: Color, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 64.dp).clip(RoundedCornerShape(16.dp)).background(c.surface).clickable(role = Role.Button, onClick = onClick).padding(16.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        if (g != null) Badge(g, colour)
        Column(Modifier.weight(1f)) {
            Text(title, color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text(about, color = c.textMuted, fontSize = 14.sp)
        }
        GlyphIcon(Glyph.Chevron, c.textMuted, 20.dp)
    }
}

/** Comes into view, with a thick edge, when it is what was looked for. */
@Composable
private fun Sought(label: String, content: @Composable () -> Unit) {
    val c = LocalDmColors.current
    val here = LocalSought.current == label
    val into = remember { androidx.compose.foundation.relocation.BringIntoViewRequester() }
    LaunchedEffect(here) { if (here) { kotlinx.coroutines.delay(100); into.bringIntoView() } }
    Box(Modifier.bringIntoViewRequester(into).then(if (here) Modifier.border(3.dp, c.route, RoundedCornerShape(16.dp)) else Modifier)) { content() }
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
private fun Section(title: String, g: Glyph? = null, colour: Color = Color.Unspecified, /** Its one switch says it already. */ untitled: Boolean = false, content: @Composable () -> Unit) = Sought(title) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        if (!untitled) Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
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

/** What the map shows over the roads: on the phone and in the car. */
@Composable
internal fun LayerToggles(v: Settings.Values, onChange: ((Settings.Values) -> Settings.Values) -> Unit) = Column {
    val l = v.layers
    Toggle("Live traffic", l.traffic) { on -> onChange { it.copy(layers = it.layers.copy(traffic = on)) } }
    Toggle("Street names", l.streets) { on -> onChange { it.copy(layers = it.layers.copy(streets = on)) } }
    Toggle("Speed limit signs", l.limits) { on -> onChange { it.copy(layers = it.layers.copy(limits = on)) } }
    Toggle("Fuel, parking and charging", l.places) { on -> onChange { it.copy(layers = it.layers.copy(places = on)) } }
    if (l.places) Text("On Home, before you set off. Tap one to see the way there.", color = LocalDmColors.current.textMuted, fontSize = 14.sp)
    Toggle("Speed cameras", l.cameras) { on -> onChange { it.copy(layers = it.layers.copy(cameras = on)) } }
    Toggle("Immersive 3D", l.immersive) { on -> onChange { it.copy(layers = it.layers.copy(immersive = on)) } }
    if (l.immersive) Text("The road as it lies ahead. On an open road you look from higher up and see about the next minute of it, further the faster you go. Before a junction the view comes down to it, and the lanes to use light up. Main roads keep their colours. Only the buildings beside your route stand up, and one that a turn is told by, such as a church, stands out. Roads that cross over yours are see-through. Heights and roofs that the map does not know are a guess. It takes more battery: a warm phone leaves out trees and windows first, then buildings. The lamps of a light do not show which is on.", color = LocalDmColors.current.textMuted, fontSize = 15.sp)
    Toggle("Buildings in 3D", l.buildings) { on -> onChange { it.copy(layers = it.layers.copy(buildings = on)) } }
    Toggle("Hills", l.hills) { on -> onChange { it.copy(layers = it.layers.copy(hills = on)) } }
    if (v.tomtomKey.isNotBlank()) Toggle("Where TomTom's map differs", l.differs) { on -> onChange { it.copy(layers = it.layers.copy(differs = on)) } }
    Toggle("Satellite pictures", l.satellite) { on -> onChange { it.copy(layers = it.layers.copy(satellite = on)) } }
    if (l.satellite) Text(
        if (v.offlineOnly) "Not now: Offline only is on." else if (v.tomtomKey.isBlank()) "They need your TomTom key: Settings, Navigation, Advanced."
        else "On the phone's map when you are not driving. TomTom gets which part of the map you look at. Pictures © TomTom and its suppliers.", color = LocalDmColors.current.textMuted, fontSize = 15.sp)
    Text("Only what is drawn on the map. Camera warnings have their own switch, under Voice.", color = LocalDmColors.current.textMuted, fontSize = 15.sp)
}

/** What is worth changing in the middle of a drive: big, few, and one tap each. */
@Composable
internal fun QuickSettings(v: Settings.Values, onChange: ((Settings.Values) -> Settings.Values) -> Unit) = Column {
    val c = LocalDmColors.current
    Text("What is said", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
    Choice(listOf(0 to "All", 1 to "Brief", 3 to "Alerts only", 2 to "Mute"), if (!v.voice) 2 else if (v.alertsOnly) 3 else if (v.brief) 1 else 0) { x ->
        onChange { if (x == 2) it.copy(voice = false) else it.copy(voice = true, brief = x == 1, alertsOnly = x == 3) }
    }
    Text("How the map lies", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
    Choice(com.drivemate.app.data.MapView.entries.map { it to it.label }, v.mapView) { x -> onChange { it.copy(mapView = x) } }
    Toggle("Speed camera warnings", v.cameraWarnings) { on -> onChange { it.copy(cameraWarnings = on) } }
    Toggle("Show what is playing", v.musicStrip) { on -> onChange { it.copy(musicStrip = on) } }
}

/** The switch on every screen. [onToggle] null: the row it is in is what is pressed. */
@Composable
internal fun DmSwitch(on: Boolean, onToggle: ((Boolean) -> Unit)?) {
    val c = LocalDmColors.current
    Switch(checked = on, onCheckedChange = onToggle, colors = SwitchDefaults.colors(checkedTrackColor = c.route, checkedThumbColor = c.onRoute, uncheckedTrackColor = c.ground, uncheckedThumbColor = c.textMuted, uncheckedBorderColor = c.textMuted))
}

/** One of a few, each on its own line. */
@Composable
internal fun <T> Choice(all: List<Pair<T, String>>, now: T, enabled: (T) -> Boolean = { true }, /** Why one cannot be picked, beside it. */ note: (T) -> String = { "" }, onPick: (T) -> Unit) {
    val c = LocalDmColors.current
    Column {
        for ((x, label) in all) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).selectable(x == now, enabled = enabled(x), role = Role.RadioButton) { onPick(x) }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected = x == now, onClick = null, enabled = enabled(x), colors = RadioButtonDefaults.colors(selectedColor = c.route, unselectedColor = c.textMuted))
            Text(label, color = if (enabled(x)) c.text else c.textMuted, fontSize = 16.sp, modifier = Modifier.weight(1f).padding(start = 10.dp))
            if (note(x).isNotEmpty()) Text(note(x), color = c.textMuted, fontSize = 15.sp)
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
    Choice(com.drivemate.app.data.VehicleKind.entries.map { it to it.label }, v.kind) { k -> if (k != v.kind) onChange(com.drivemate.app.data.Vehicle(k, clean = v.clean, avoidZones = v.avoidZones, fuel = v.fuel, mpg = v.mpg)) }
    if (v.kind.sized) {
        val text = com.drivemate.app.data.Vehicle.Companion
        Size("Height", text.metresText(v.heightM), { onChange(v.copy(heightM = step(v.heightM, -0.05, 1.5, 5.5))) }) { onChange(v.copy(heightM = step(v.heightM, 0.05, 1.5, 5.5))) }
        Size("Width", text.metresText(v.widthM), { onChange(v.copy(widthM = step(v.widthM, -0.05, 1.5, 3.5))) }) { onChange(v.copy(widthM = step(v.widthM, 0.05, 1.5, 3.5))) }
        Size("Length", text.metresText(v.lengthM), { onChange(v.copy(lengthM = step(v.lengthM, -0.5, 3.0, 25.0))) }) { onChange(v.copy(lengthM = step(v.lengthM, 0.5, 3.0, 25.0))) }
        Size("Weight, fully loaded", text.tonnesText(v.weightT), { onChange(v.copy(weightT = step(v.weightT, -0.5, 1.0, 44.0))) }) { onChange(v.copy(weightT = step(v.weightT, 0.5, 1.0, 44.0))) }
        Size("Heaviest axle", if (v.axleT == 0.0) "Not given: worked out from the weight" else text.tonnesText(v.axleT), { onChange(v.copy(axleT = if (v.axleT <= 1.0) 0.0 else step(v.axleT, -0.5, 1.0, 12.0))) }) { onChange(v.copy(axleT = if (v.axleT == 0.0) 2.0 else step(v.axleT, 0.5, 1.0, 12.0))) }
        Text("Routes keep off roads with a lower limit, and the speed limits shown are the ones for this vehicle. The map does not know every sign: the signs on the road come first.",
            color = c.textMuted, fontSize = 15.sp)
    }
    if (v.kind == com.drivemate.app.data.VehicleKind.Taxi) Text("Routes are a car's: bus lanes that let taxis in are not used.", color = c.textMuted, fontSize = 15.sp)
    if (v.kind != com.drivemate.app.data.VehicleKind.Electric) {
        Text("Runs on", color = c.text, fontSize = 16.sp)
        Choice(com.drivemate.app.data.Vehicle.Fuel.entries.map { it to it.label }, v.fuel) { f -> onChange(v.copy(fuel = f)) }
        Size("Miles to the gallon", if (v.mpg == 0) "Not given" else "${v.mpg} mpg", { onChange(v.copy(mpg = if (v.mpg <= 10) 0 else v.mpg - 1)) }) { onChange(v.copy(mpg = if (v.mpg == 0) 40 else minOf(120, v.mpg + 1))) }
        Text("With this, a route shows about what its fuel costs. Use what you really get.", color = c.textMuted, fontSize = 15.sp)
        Toggle("Meets the clean air standard", v.clean) { on -> onChange(v.copy(clean = on)) }
        Text(when (v.fuel) {
            com.drivemate.app.data.Vehicle.Fuel.Petrol -> "Most petrol from 2006 does. Check yours on GOV.UK."
            com.drivemate.app.data.Vehicle.Fuel.Diesel -> "Most diesel from late 2015 does. Check yours on GOV.UK."
            com.drivemate.app.data.Vehicle.Fuel.Hybrid -> "It goes by the engine: most petrol from 2006 and diesel from late 2015. Check yours on GOV.UK."
        }, color = c.textMuted, fontSize = 15.sp)
    }
    Toggle("Keep out of paid zones", v.avoidZones) { on -> onChange(v.copy(avoidZones = on)) }
    Text("Prices looked up on 26 December 2026. Bradford's and Portsmouth's zones are not on our map yet.", color = c.textMuted, fontSize = 15.sp)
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

/** What the driver says of the battery: the car itself cannot be asked. */
@Composable
private fun EvSection(e: com.drivemate.app.data.EvRange, onChange: (com.drivemate.app.data.EvRange) -> Unit) = Section("Electric range") {
    val c = LocalDmColors.current
    fun miles(m: Int) = if (m == 0) "Not set" else "$m miles" + if (Engine.kilometres) " (${(m * 1.609344).roundToInt()} km)" else ""
    Size("On a full battery, as you find it", miles(e.fullMiles), { onChange(e.copy(fullMiles = if (e.fullMiles <= 40) 0 else e.fullMiles - 10)) }) { onChange(e.copy(fullMiles = if (e.fullMiles == 0) 150 else minOf(600, e.fullMiles + 10))) }
    if (e.set) {
        val now = System.currentTimeMillis()
        Size("In the battery now", "${e.chargePct}%" + if (e.old(now)) ", from a while ago" else "", { onChange(e.copy(chargePct = maxOf(0, e.chargePct - 5), chargeAtMs = now)) }) { onChange(e.copy(chargePct = minOf(100, e.chargePct + 5), chargeAtMs = now)) }
        Size("Always keep", "${e.reservePct}%", { onChange(e.copy(reservePct = maxOf(5, e.reservePct - 5))) }) { onChange(e.copy(reservePct = minOf(50, e.reservePct + 5))) }
        Size("The battery holds", "${e.batteryKwh} kWh", { onChange(e.copy(batteryKwh = maxOf(10, e.batteryKwh - 5))) }) { onChange(e.copy(batteryKwh = minOf(200, e.batteryKwh + 5))) }
        Size("Charges at up to", "${e.mostKw} kW", { onChange(e.copy(mostKw = maxOf(20, e.mostKw - 10))) }) { onChange(e.copy(mostKw = minOf(350, e.mostKw + 10))) }
        Text("Plug", color = c.text, fontSize = 16.sp)
        Choice(com.drivemate.app.data.EvRange.Plug.entries.map { it to it.label }, e.plug) { onChange(e.copy(plug = it)) }
    }
    Text("For an electric car, set above. DriveMate cannot read your car: what it says about range is worked out from these figures with 12% taken off, and is an estimate. Cold, wind and speed take more.", color = c.textMuted, fontSize = 15.sp)
}
