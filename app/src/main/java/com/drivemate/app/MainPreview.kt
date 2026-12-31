package com.drivemate.app

import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.PreviewScreen
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
internal fun MainState.Preview() {
    val gpsState by gps.state.collectAsState()
    val preview by routing.preview.collectAsState()
    val v by settings.values.collectAsState()
    // Settings, with what was chosen for this trip alone.
    val tv = routing.trip.collectAsState().value?.on(settings.values.collectAsState().value) ?: settings.values.collectAsState().value
    val p = preview
    PreviewScreen(
        map = { m, keep -> MapHere(m, 0.5f, keep) }, onRoom = { top, bottom, left -> room = Triple(top, bottom, left) },
        placeOf = { app.phoneMap.screenAt(it) }, moved = app.phoneMap.moved.collectAsState().value, onWhole = app.phoneMap::recentre,
        turns = { withContext(Dispatchers.Default) { routing.turns(tv.avoid) } },
        // Each one plans again at once, and is for this trip only: Settings stay as they are.
        choices = wanted?.let { to ->
            fun choice(label: String, on: Boolean, change: (com.drivemate.app.data.TripOptions) -> com.drivemate.app.data.TripOptions) = com.drivemate.app.ui.RouteChoice(label, on) { routing.trip.value = change(com.drivemate.app.data.TripOptions.of(app.choices())); plan(to, p?.wayIn) }
            listOf(
                choice("Avoid tolls", tv.avoidTolls) { it.copy(avoidTolls = !it.avoidTolls) },
                choice("Avoid motorways", tv.avoidMotorways) { it.copy(avoidMotorways = !it.avoidMotorways) },
                choice("Avoid ferries", tv.avoidFerries) { it.copy(avoidFerries = !it.avoidFerries) },
                choice("Avoid unpaved roads", tv.avoidUnpaved) { it.copy(avoidUnpaved = !it.avoidUnpaved) },
                choice("Avoid difficult junctions", tv.avoidHard) { it.copy(avoidHard = !it.avoidHard) },
                choice("Keep out of paid zones", tv.vehicle.avoidZones) { it.copy(avoidZones = !it.avoidZones) },
            )
        }.orEmpty(),
        onAddStop = { screen = Screen.AddStop }, onStops = { stops = it; wanted?.let { w -> plan(w, p?.wayIn) } },
        onBestOrder = { p?.let { routing.bestOrder(it) }?.let { best -> stops = best; wanted?.let { w -> plan(w, p.wayIn) }; "In the quickest order" } ?: "This is the quickest order" },
        onTheWay = p?.plan?.options?.getOrNull(p.selected)?.let { way ->
            com.drivemate.app.ui.OnTheWay(
                find = { k -> routing.onTheWay(k.offlineKinds, way.points, 0.0, p.from, doubleArrayOf(p.aim.lat, p.aim.lon), p.stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), tv.avoid,
                    price = if (k == NearbyKind.Fuel) app::fuelPence else null) },
                pence = app::fuelPence,
                // Where it comes along the way, among the stops there are already, the quickest order decides if the driver asks.
                pick = { w -> stops = listOf(SavedPlace(w.place.name, w.place.area, w.place.lat, w.place.lon)) + stops; wanted?.let { x -> plan(x, p.wayIn) }; null },
            )
        },
        onParkingThere = wanted?.let { to -> { nearbyAt = NearbyAt(NearbyKind.Parking, to.lat, to.lon, "Near ${to.name}"); screen = Screen.Nearby } },
        leaveBy = p?.let { now -> { at -> leaveWords(routing.leaveBy(now, nextAt(at)), at) } },
        arriveIf = p?.let { now -> { at -> nextAt(at).let { leave -> arriveWords(leave, routing.secondsAt(now, leave)) } } },
        favourite = wanted?.let { to -> v.favourites.any(to::samePlace).let { kept -> kept to { settings.favourite(to, !kept) } } },
        goal = wanted?.let { to -> com.drivemate.app.ui.GoalChoice(tv.goal) { g -> routing.trip.value = com.drivemate.app.data.TripOptions.of(app.choices()).copy(goal = g); plan(to, p?.wayIn) } },
        keeping = wanted?.let { to ->
            com.drivemate.app.ui.TripKeeping(
                start = fromPlace?.name, onStart = { screen = Screen.PickStart },
                onSwap = {
                    val e = gps.state.value.here
                    val end = fromPlace ?: e?.let { SavedPlace(roadHere.ifBlank { "Where I was" }, "", it.lat, it.lon) }
                    if (end != null) { fromPlace = to; wanted = end; stops = stops.reversed(); plan(end) }
                },
                onHere = { fromPlace = null; plan(to, p?.wayIn) },
                onSave = { routeNow()?.let { app.book.save(it); "Saved under Trips as ${it.name}" }.orEmpty() },
                onShare = { routeNow()?.let { activity.sendRoute(it) } },
                plan = { day, at, arrive ->
                    val time = day.atTime(at)
                    val route = routeNow()
                    val leave = if (p == null || route == null || !time.isAfter(java.time.LocalDateTime.now())) null else if (arrive) routing.leaveBy(p, time) else time
                    if (leave == null || route == null) "That is too soon, or past." else {
                        fun ms(t: java.time.LocalDateTime) = t.atZone(java.time.ZoneId.systemDefault()).toInstant().toEpochMilli()
                        app.book.plan(com.drivemate.app.data.PlannedDrive(java.util.UUID.randomUUID().toString(), route, ms(leave), if (arrive) ms(time) else null))
                        TripAlarm.schedule(app)
                        "Kept under Trips. Leave ${leave.format(java.time.format.DateTimeFormatter.ofPattern("EEEE HH:mm", java.util.Locale.UK))}, by the usual traffic. " +
                            if (activity.getSystemService(android.app.NotificationManager::class.java).areNotificationsEnabled()) "A reminder comes about 15 minutes before." else "Notifications are off for DriveMate: allow them in Android's settings to be reminded."
                    }
                },
            )
        },
        onWayIn = { i -> wanted?.let { plan(it, i) } },
        charging = p?.takeIf { v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric && v.ev.set }?.let { now ->
            com.drivemate.app.ui.ChargeWays(plan = { routing.chargePlan(now, v.ev) }, use = { c -> charge = c; stops = c.places; wanted?.let { plan(it, now.wayIn) } },
                used = charge?.takeIf { c -> c.stops.isNotEmpty() && c.places == now.stops })
        },
        ready = p?.plan?.options?.getOrNull(p.selected)?.let { o ->
            val secs = o.secondsWith(p.traffic[o.index]?.delayS)
            remember(p, v.breakReminder) {
                com.drivemate.app.data.Ready.items(o, secs, java.time.LocalDate.now(), routing.core.mapDate, app.battery(),
                    activity.getSystemService(android.os.BatteryManager::class.java)?.isCharging == true,
                    weather = p.weather.orEmpty().map { it.text }, breaks = v.breakReminder && p.stops.isEmpty(), dataReady = p.rulesReady,
                    owed = PayLater.untold(app, v.payReminders))
            }
        }.orEmpty(),
        costOf = app::costWords, fuelOf = app::fuelPounds,
        detail = mapPacks.ui.collectAsState().value.let { packs ->
            val way = p?.plan?.options?.getOrNull(p.selected)
            remember(way, packs.status, packs.packs) { way?.let { mapPacks.missing(it.points) }.orEmpty() }.takeIf { it.isNotEmpty() && !v.offlineOnly }?.let { l ->
                "No detailed map yet for ${l.take(3).joinToString(", ") { it.name }}${if (l.size > 3) " and ${l.size - 3} more" else ""} (${l.sumOf { it.bytes } / 1_000_000} MB). The way is right without it, but streets and buildings are missing." to {
                    l.forEach { mapPacks.download(it, false) }
                    if (routing.core.onWifi()) "Fetching them now" else "They need Wi-Fi: get them in Settings, under Offline Maps & System"
                }
            }
        },
        range = v.ev.takeIf { v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric && it.set },
        preview = p ?: RoutingController.Preview(wanted ?: SavedPlace("Places near you", "", 0.0, 0.0), planning = false, error = startError),
        fromWhere = roughWords(gpsState),
        startError = startError,
        onSelect = routing::select,
        onGo = if (fromPlace != null) ({ fromPlace = null; wanted?.let { plan(it, p?.wayIn) } }) else ({
            val to = p?.to
            startError = routing.startDrive(voice, tv.avoid, v.sectionFrom, v.sectionTo) { pts, marks, lanes -> feed.setRoute(pts, marks, lanes) }
            if (startError == null) {
                to?.let(settings::addRecent)
                feed.setAlternatives(null)
                feed.follow()
                screen = Screen.Home
            }
        }),
        onBack = { goHome() },
    )
}
