package com.drivemate.app

import java.io.File
import android.Manifest
import android.app.Application
import android.content.Intent
import android.content.pm.PackageManager
import android.os.SystemClock
import androidx.core.content.ContextCompat
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Navigation
import com.drivemate.app.location.GpsSource
import com.drivemate.app.location.TraceRecorder
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapFeed
import com.drivemate.app.map.MapPacks
import com.drivemate.app.update.MapUpdates
import com.drivemate.app.online.Online
import com.drivemate.app.online.TrafficLayer
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.routing.TripKeeper
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Everything that must keep going whatever is on screen: GPS, the drive, the
 * voice, the maps' shared state. The phone screen and the car screen (Android
 * Auto) are both just views of this.
 */
class DriveMateApp : Application() {
    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    lateinit var gps: GpsSource
    lateinit var settings: Settings
    lateinit var online: Online
    lateinit var routing: RoutingController
    lateinit var voice: Voice
    lateinit var control: com.drivemate.app.voice.VoiceControl
        private set
    lateinit var sunlight: com.drivemate.app.ui.theme.Sunlight
        private set
    lateinit var blocks: com.drivemate.app.routing.RoadBlocks
        private set
    lateinit var music: com.drivemate.app.voice.Music
        private set
    lateinit var dashcam: com.drivemate.app.dashcam.Dashcam
        private set
    lateinit var trips: TripKeeper
        private set
    lateinit var mistakes: com.drivemate.app.data.MapMistakes
        private set
    lateinit var reviews: com.drivemate.app.data.RoadReviews
        private set
    lateinit var updates: MapUpdates
        private set
    /** Keeps somebody told of the trip by text message, when the driver asked for that. */
    lateinit var texts: com.drivemate.app.routing.TripTexts
        private set
    /** What others have sent of the roads. */
    lateinit var friends: com.drivemate.app.routing.SharedHazards
    /** Reports of all drivers who use the same server; none unless its address is in Settings. */
    lateinit var reports: com.drivemate.app.online.SharedReports
        private set
    lateinit var mapPacks: MapPacks
    val feed = MapFeed()
    lateinit var phoneMap: MapEngine
    private var trafficJob: Job? = null
    private var keepJob: Job? = null
    private var resumed = false
    /** DriveMate is on the phone's screen: only then, or on a drive, is traffic fetched. */
    val onScreen = kotlinx.coroutines.flow.MutableStateFlow(false)

    override fun onCreate() {
        super.onCreate()
        com.drivemate.app.data.CrashLog.install(this)
        gps = GpsSource(this)
        settings = Settings(this)
        mistakes = com.drivemate.app.data.MapMistakes(this)
        reviews = com.drivemate.app.data.RoadReviews(this)
        val used = getSharedPreferences("key-use", MODE_PRIVATE)
        online = Online({ settings.values.value.tomtomKey }, { settings.values.value.hereKey },
            use = com.drivemate.app.online.KeyUse(load = { used.getString("month", null) }, save = { used.edit().putString("month", it).apply() }),
            london = { settings.values.value.londonNews }, highwaysKey = { settings.values.value.highwaysKey },
            allows = { p -> settings.values.value.let { v -> !v.offlineOnly && when (p) {
                Online.Purpose.Traffic -> v.onlineTraffic
                Online.Purpose.Search -> v.onlineSearch
                Online.Purpose.Chargers -> v.onlineChargers
                Online.Purpose.Pictures -> v.layers.satellite
            } } })
        routing = RoutingController(this, scope, online, pace = { settings.values.value.pace },
            onLearned = { r -> settings.update { it.copy(driveRatios = (it.driveRatios + r).takeLast(20)) } }, onArrived = { d -> scope.launch(Dispatchers.IO) { arrivals.add(d) } })
        voice = Voice(this, carSound = { settings.values.value.sound(it) }, pauseSpeech = { settings.values.value.pausePodcasts }, inCalls = { settings.values.value.inCalls }, projecting = { carScreen.value })
        music = com.drivemate.app.voice.Music(this)
        dashcam = com.drivemate.app.dashcam.Dashcam(this, scope,
            choice = { settings.values.value.let { com.drivemate.app.dashcam.Dashcam.Choice(it.dashcam, it.dashcamGb, it.dashcamSound) } },
            driving = { routing.drive.value.let { it != null && it.ui.value.state?.arrived != true } }, onScreen = { onScreen.value })
        trips = TripKeeper(this)
        texts = com.drivemate.app.routing.TripTexts(this)
        friends = com.drivemate.app.routing.SharedHazards(this)
        reports = com.drivemate.app.online.SharedReports { settings.values.value.let { v -> if (v.shareReports && !v.offlineOnly) v.reportsServer else "" } }
        sunlight = com.drivemate.app.ui.theme.Sunlight(this)
        control = com.drivemate.app.voice.VoiceControl(this, scope)
        blocks = com.drivemate.app.routing.RoadBlocks(this)
        routing.blocked = blocks::incidents
        routing.wantsWeather = { settings.values.value.let { it.weather && !it.offlineOnly } }
        routing.avoidNow = { choices().avoid }
        routing.lastStop = { p -> settings.values.value.stoppedAt.firstOrNull { it.place.samePlace(p) } }
        // Android Auto comes and goes: directions on "Car speakers" follow it.
        runCatching { androidx.car.app.connection.CarConnection(this).type.observeForever { carScreen.value = it == androidx.car.app.connection.CarConnection.CONNECTION_TYPE_PROJECTION } }
        scope.launch {
            var was: String? = null
            voice.car.collect { now ->
                val gone = was
                was = now
                if (gone != null && now == null) carGone(gone)
            }
        }
        routing.vehicle = { choices().vehicle }
        scope.launch(Dispatchers.IO) { com.drivemate.app.engine.RoadRules.load(assets); while (!routing.core.installed()) delay(5_000); routing.bindRules() }
        com.drivemate.app.map.Heat.watch(this)
        // The building driven to stands out; not for a postcode, which is many houses.
        scope.launch {
            routing.drive.collect { d ->
                val u = d?.ui?.value
                if (u == null || POSTCODE.matches(d.destinationName.trim())) feed.setTarget(Double.NaN, Double.NaN) else feed.setTarget(u.toLat, u.toLon)
            }
        }
        scope.launch { while (true) { com.drivemate.app.map.Heat.look(); delay(10_000) } }
        scope.launch(Dispatchers.Default) { while (!routing.core.installed()) delay(5_000); if (blocks.incidents().isNotEmpty()) routing.goRound(routing.trouble.current()) }
        phoneMap = MapEngine(this)
        feed.add(phoneMap)
        mapPacks = MapPacks(this, scope) { reloadMaps() }
        reloadMaps()
        updates = MapUpdates(scope, routing.core, mapPacks, driving = { routing.drive.value != null || moved() }, onWifi = { !settings.values.value.offlineOnly && routing.core.onWifi() }, onNewRouting = {
            routing.reopen()
            loadRoadside()
            feed.setHeights(heights())
            feed.setTerrain(terrain())
        }, trust = com.drivemate.app.update.ListTrust(this))
        feed.setHeights(heights())
        feed.setTerrain(terrain())
        routing.newestRouting = updates::newestRouting
        scope.launch(Dispatchers.IO) {
            com.drivemate.app.engine.Engine.version // loads the native library
            loadRoadside()
            reviews.all.collect { Navigation.setAnswers(reviews.answers()) }
        }
        scope.launch { updates.watch() }
        scope.launch {
            settings.values.collect {
                voice.muted = !it.voice
                voice.brief = it.brief
                voice.alertsOnly = it.alertsOnly
                voice.volume = it.voiceVolume / 100f
                voice.speedWarning = it.speedWarning
                voice.quiet = it.quiet
                voice.autoReroute = it.rerouting != com.drivemate.app.data.Rerouting.Manual
                voice.speaker = it.speaker
                phoneMap.setView(it.mapView)
                feed.setLayers(it.layers)
                feed.setCarIcon(it.carIcon)
                voice.sayBends = it.sayBends
                voice.cameras = it.cameraWarnings
                if (com.drivemate.app.engine.Engine.kilometres != it.kilometres) com.drivemate.app.engine.Engine.kilometres = it.kilometres
                feed.setCalm(it.calmMap || !android.animation.ValueAnimator.areAnimatorsEnabled())
            }
        }
        // Pictures from above: on the phone's own map, while its screen is on and nobody is being guided.
        scope.launch {
            kotlinx.coroutines.flow.combine(settings.values, routing.drive, _free, onScreen) { v, d, f, seen -> seen && d == null && f == null && v.layers.satellite && online.canPictures }
                .distinctUntilChanged().collectLatest { if (it) com.drivemate.app.map.Pictures(phoneMap, online::picture).run() }
        }
        scope.launch(Dispatchers.IO) { TripAlarm.schedule(this@DriveMateApp) }
        startGpsIfAllowed()
        // Every GPS estimate (fix or prediction) goes to the drive, if there is one, and to the maps.
        var gpsOffSaid = false
        var shownRough: com.drivemate.app.engine.GpsFilter.Estimate? = null
        var gpsDeniedSaid = false
        scope.launch {
            gps.state.collect { st ->
                val d = routing.drive.value
                d?.gpsStatus(st.providerOn, st.permitted)
                _free.value?.gpsStatus(st.providerOn, st.permitted)
                // Say it once each time location goes off during a drive.
                if (d != null && !st.providerOn && !gpsOffSaid) voice.say("Location is off. Turn it on to keep your place.")
                if (d != null && !st.permitted && !gpsDeniedSaid) voice.say("Location permission is off. Allow it in Settings.")
                gpsOffSaid = !st.providerOn && d != null
                gpsDeniedSaid = !st.permitted && d != null
                val e = st.estimate
                if (e == null) {
                    // Before the first fix the map shows about where the phone is, not the whole country.
                    val about = st.rough?.place
                    if (about != null && d == null && about !== shownRough) {
                        shownRough = about
                        feed.updateCar(SystemClock.elapsedRealtimeNanos() / 1e9, about.lat, about.lon, 0.0, 0.0, false, 0.0) // north up: which way the car points is not known
                    }
                    return@collect
                }
                if (d != null) {
                    d.onEstimate(e, System.currentTimeMillis())
                    driveLog.put(d.ui.value, e.lat, e.lon, st.rawAccuracyM ?: Double.NaN, com.drivemate.app.diagnostics.DriveLog.Phone(
                        com.drivemate.app.map.FrameStats.fps, com.drivemate.app.map.FrameStats.worstMs, com.drivemate.app.map.Heat.level, battery(),
                        com.drivemate.app.map.FrameStats.answerMs, if (driveLog.on) com.drivemate.app.map.Tidying.count() else null, phoneMap.cameraMode.name))
                    val n = d.ui.value.state
                    if (n != null && n.onRoute && !n.turnRound) {
                        // The step to do next, unless it is just "carry on" or the arrival.
                        val step = d.ui.value.steps.getOrNull(n.stepIndex)
                        val turn = step?.takeIf {
                            it.type != Navigation.Maneuver.Depart && (it.type != Navigation.Maneuver.Continue || it.laneArrows.isNotEmpty()) &&
                                it.type != Navigation.Maneuver.Arrive
                        }
                        val turnAt = turn?.atM ?: -1.0
                        // Round a roundabout to its exit, or round a long turn; a slip road is shown by its start.
                        val slip = turn?.type == Navigation.Maneuver.ExitLeft || turn?.type == Navigation.Maneuver.ExitRight
                        val turnEnd = if (turn != null && !slip && turn.leaveAtM > turn.atM) turn.leaveAtM else -1.0
                        val closeUp = turn != null && (turn.type == Navigation.Maneuver.ExitLeft || turn.type == Navigation.Maneuver.ExitRight ||
                            ((turn.type == Navigation.Maneuver.KeepLeft || turn.type == Navigation.Maneuver.KeepRight) && n.roadRefStyle != Navigation.RefStyle.Other))
                        feed.setNextRoad(turn?.let { it.road.ifBlank { it.ref } }.orEmpty())
                        feed.updateCar(e.tSeconds, n.snappedLat, n.snappedLon, e.speedMps, e.headingDeg, true, n.alongM, turnAt, turnEnd, closeUp, n.speedLimitMph, n.alongM + n.remainingM)
                        return@collect
                    }
                }
                val f = _free.value
                if (d == null && f != null) {
                    f.onEstimate(e)
                    val s = f.ui.value.state
                    // On the road when it is known which one, else where the GPS says.
                    feed.updateCar(e.tSeconds, if (s.sure) s.lat else e.lat, if (s.sure) s.lon else e.lon, e.speedMps, e.headingDeg, false, 0.0, limitMph = s.limitMph)
                    return@collect
                }
                feed.updateCar(e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, false, 0.0)
            }
        }
        scope.launch { roadTrafficLoop() }
        scope.launch { careLoop() }
        // While driving: keep going with the screen off (foreground service), and live traffic.
        scope.launch {
            routing.drive.collect { d ->
                gps.feelMotion(d != null)
                dashcam.drive(d != null)
                gps.watchSignals(d != null)
                if (d != null && settings.values.value.recordDrives) driveLog.start() else driveLog.stop()
                trafficJob?.cancel()
                keepJob?.cancel()
                weatherJob?.cancel()
                if (d == null) {
                    drivenSince?.let { at -> if (reviews.waiting.any { it.timeMs == at }) toReview.value = at }
                    drivenSince = null
                    texts.end(arrived = false)
                    music.stop()
                    if (_free.value == null) stopService(Intent(this@DriveMateApp, NavigationService::class.java))
                    return@collect
                }
                ContextCompat.startForegroundService(this@DriveMateApp, Intent(this@DriveMateApp, NavigationService::class.java))
                val startMs = System.currentTimeMillis()
                drivenSince = startMs
                toReview.value = null
                stopFreeDrive()
                drivenAway()
                d.onLanes = feed::setLanes
                d.onAhead = feed::setDiffers
                d.onDifferences = { reviews.driven(startMs, it, routing.core.mapDate) }
                trafficJob = scope.launch { trafficLoop(d) }
                keepJob = scope.launch { keepLoop(d, startMs) }
                weatherJob?.cancel()
                weatherJob = scope.launch { weatherLoop(d) }
                if (settings.values.value.musicStrip) music.start()
            }
        }
    }

    /** The settings as they hold now: with what was chosen for this trip alone, if anything was. */
    fun choices(): com.drivemate.app.data.Settings.Values = settings.values.value.let { v -> routing.trip.value?.on(v) ?: v }

    /** Keeps the drive on the phone, so that it can carry on after a crash: every ten seconds, and at once when a stop is added or made. */
    private suspend fun keepLoop(d: com.drivemate.app.routing.DriveController, startMs: Long) {
        val to = SavedPlace(d.destinationName, "", d.ui.value.toLat, d.ui.value.toLon)
        var stopWas: List<SavedPlace>? = null
        var saved = 0L
        while (true) {
            val s = d.ui.value.state
            if (s?.arrived == true) return withContext(Dispatchers.IO) { trips.forget() }
            val stop = d.ui.value.stops
            val now = System.currentTimeMillis()
            if (s != null && (stop != stopWas || now - saved >= 10_000)) {
                stopWas = stop
                saved = now
                val t = TripKeeper.Trip(to, stop, d.avoid, startMs, now, s.snappedLat, s.snappedLon, s.sectionActive, routing.trip.value)
                withContext(Dispatchers.IO) { trips.save(t) }
            }
            delay(1_000)
        }
    }

    /**
     * "This road is blocked": keeps off the next [metres] of the route for an hour and goes round. What was done, in words, for the screen;
     * the voice says it too. When there is no way round nothing is blocked: a driver must not be led in circles.
     */
    suspend fun blockAhead(metres: Double): String {
        val d = routing.drive.value ?: return ""
        val e = d.place ?: return "Waiting for your position"
        val ahead = com.drivemate.app.routing.RoadBlocks.ahead(d.routePoints(), d.alongM(), metres)
        if (ahead.size < 4) return "You are nearly there"
        blocks.add(ahead)
        val ui = d.ui.value
        val stop = d.stops()
        val found = withContext(Dispatchers.Default) {
            routing.goRound(routing.trouble.current())
            routing.wayRound(e, doubleArrayOf(ui.toLat, ui.toLon), stop, d.avoid)
        }
        if (routing.drive.value !== d) return ""
        if (!found) {
            undoBlock()
            return "There is no other way round".also(d::tell)
        }
        d.useLive()
        d.replanNow()
        return "Going round".also(d::tell)
    }

    private var corrected: Navigation.Difference? = null

    /** The driver puts the limit on this road right: used at once and on later drives, kept on this phone. What was done, in words. */
    fun correctLimit(mph: Int): String {
        val place = routing.drive.value?.correctLimit(mph) ?: return "Only on the route"
        reviews.corrected(place, mph, System.currentTimeMillis(), routing.core.mapDate)
        corrected = place
        return "$mph mph on ${place.road.ifBlank { "this road" }}, from now on"
    }

    /** Takes the last correction back. */
    fun undoLimit(): String {
        val was = corrected ?: return ""
        corrected = null
        reviews.takeBack(was)
        routing.drive.value?.correctLimit(was.mapMph)
        return "As it was"
    }

    /** One tap: the place is kept on this phone, to look at when parked. */
    fun markHere(kind: String): String {
        val e = gps.state.value.estimate ?: return "Waiting for your position"
        val road = routing.drive.value?.ui?.value?.state?.roadName.orEmpty()
        mistakes.add(com.drivemate.app.data.MapMistakes.Mistake(kind, road, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 1.5 && !it.isNaN() }, System.currentTimeMillis(), routing.core.mapDate))
        marked = SystemClock.elapsedRealtime()
        val what = com.drivemate.app.routing.SharedHazards.Kind.of(kind)
        if (reports.on && what != com.drivemate.app.routing.SharedHazards.Kind.Other) {
            val h = com.drivemate.app.routing.SharedHazards.Hazard(what, road, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 1.5 && !it.isNaN() }, System.currentTimeMillis())
            scope.launch(Dispatchers.IO) { runCatching { reports.send(h) } }
            return "Marked, and on its way to other drivers"
        }
        return "Marked. It is in Settings, under Offline Maps & System, when you are parked"
    }

    private var drivenSince: Long? = null

    /** The drive that has just ended, by when it began, while the maps differed on roads it went along and nobody has been asked yet. */
    val toReview = kotlinx.coroutines.flow.MutableStateFlow<Long?>(null)

    private var marked = 0L

    /** What was marked last, as a message for another driver; null when that is too long ago. */
    fun hazardWords(): String? {
        val m = mistakes.all.value.lastOrNull()?.takeIf { marked > 0 && SystemClock.elapsedRealtime() - marked < 30 * 60_000 } ?: return null
        return com.drivemate.app.routing.SharedHazards.text(com.drivemate.app.routing.SharedHazards.Hazard(com.drivemate.app.routing.SharedHazards.Kind.of(m.kind), m.road, m.lat, m.lon, m.headingDeg, m.timeMs))
    }

    /**
     * Every few seconds while driving: what others have sent of the road ahead, a break when it is time for one, and the texts to whoever is
     * kept told.
     */
    private suspend fun careLoop() = kotlinx.coroutines.coroutineScope {
        var askedReports = 0L
        // The same list for as long as nothing in it changes, so that it is laid on the route once.
        var from: Triple<Any, Any, Boolean>? = null
        var list = emptyList<com.drivemate.app.routing.SharedHazards.Hazard>()
        fun remembered(a: List<com.drivemate.app.routing.SharedHazards.Hazard>, b: List<com.drivemate.app.routing.SharedHazards.Hazard>, noMobile: Boolean): List<com.drivemate.app.routing.SharedHazards.Hazard> {
            if (from?.first !== a || from?.second !== b || from?.third != noMobile) {
                from = Triple(a, b, noMobile)
                list = (a + b).filter { !noMobile || it.kind != com.drivemate.app.routing.SharedHazards.Kind.MobileCamera }
            }
            return list
        }
        val rest = com.drivemate.app.routing.BreakClock()
        val said = HashSet<com.drivemate.app.routing.SharedHazards.Hazard>()
        // One more driver who says so does not make it news.
        fun same(h: com.drivemate.app.routing.SharedHazards.Hazard) = h.copy(seenMs = 0, drivers = 0)
        var laidFor: DoubleArray? = null
        var laidOf: List<com.drivemate.app.routing.SharedHazards.Hazard>? = null
        var laid = emptyList<Pair<Double, com.drivemate.app.routing.SharedHazards.Hazard>>()
        while (true) {
            delay(3_000)
            val d = routing.drive.value
            val now = System.currentTimeMillis()
            val e = gps.state.value.estimate
            val speed = e?.speedMps ?: 0.0
            val due = rest.tick(SystemClock.elapsedRealtime(), speed) && settings.values.value.breakReminder
            if (d == null && _free.value == null) { said.clear(); laidFor = null; continue }
            fun tell(text: String) { if (d != null) d.notice(text, now) else voice.say(text) }
            val within = maxOf(400.0, speed * 25)
            // Every two minutes, and only while driving.
            if (reports.on && e != null && now - askedReports > 2 * 60_000) { askedReports = now; launch(Dispatchers.IO) { reports.refresh(e.lat, e.lon, now) } }
            else if (!reports.on && reports.near.value.isNotEmpty()) reports.clear()
            val quiet = settings.values.value.quiet
            val sent = remembered(friends.all.value, reports.near.value, com.drivemate.app.data.Alert.MobileCamera in quiet)
            if (sent.isNotEmpty()) {
                val met = if (d != null) {
                    val pts = d.routePoints()
                    if (laidOf !== sent || laidFor?.contentEquals(pts) != true) {
                        laid = withContext(Dispatchers.Default) { com.drivemate.app.routing.SharedHazards.along(pts, sent.filter { it.untilMs > now }) }
                        laidFor = pts
                        laidOf = sent
                    }
                    laid.firstOrNull { it.first - d.alongM() in 0.0..within && same(it.second) !in said }?.second
                } else e?.takeIf { it.speedMps > 3 && !it.headingDeg.isNaN() }?.let { com.drivemate.app.routing.SharedHazards.ahead(it.lat, it.lon, it.headingDeg, within, sent.filter { it.untilMs > now && same(it) !in said }) }
                if (met != null) { said += same(met); tell("Take care ahead. ${com.drivemate.app.routing.SharedHazards.words(met, now)}") }
            }
            val s = d?.ui?.value?.state
            if (d != null && s != null) {
                if (s.arrived) texts.end(arrived = true)
                else if (s.onRoute) texts.arrival(now + ((s.remainingS + (d.ui.value.trafficDelayS ?: 0.0)) * 1000).toLong(), now)
            }
            if (due && s?.arrived != true && (s == null || s.remainingS > 10 * 60)) {
                val place = if (d == null || e == null) null else routing.onTheWay(com.drivemate.app.online.NearbyKind.Food.offlineKinds, d.routePoints(), d.alongM(), doubleArrayOf(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN),
                    doubleArrayOf(d.ui.value.toLat, d.ui.value.toLon), d.stops(), d.avoid, most = 1).firstOrNull { it.aheadM < 50_000 }
                if (routing.drive.value === d) tell("You have driven for ${rest.driven}. Stop for 15 minutes when you can." + (place?.takeIf { it.place.name.isNotBlank() }?.let { " ${it.place.name} is ${com.drivemate.app.ui.distanceText(it.aheadM)} on." } ?: ""))
            }
        }
    }

    /** Puts the stops in the quickest order; what came of it, in words. */
    suspend fun bestOrder(): String {
        val d = routing.drive.value ?: return ""
        val was = d.ui.value.stops
        val (stops, savesS) = routing.bestOrder(d) ?: return "This is the quickest order"
        if (routing.drive.value !== d || d.ui.value.stops != was) return ""
        return d.setStops(stops) ?: "Saves about ${maxOf(1, (savesS / 60).toInt())} min"
    }

    /** Takes the last block back. The route stays as it is: it is a good one still, and the old one is offered if it saves time. */
    fun undoBlock() {
        blocks.undo()
        scope.launch {
            withContext(Dispatchers.Default) { routing.goRound(routing.trouble.current()) }
            routing.drive.value?.useLive()
        }
    }

    /** Heights of buildings, where the map has them: a file that comes by itself after the roads. */
    private fun heights() = java.io.File(routing.core.folder, "uk-heights.dmhigh").takeIf { it.exists() }

    /** Heights of the ground, for the shade of hills and for what a climb costs: comes in the same way. */
    private fun terrain() = File(routing.core.folder, "uk-terrain.dmhill").takeIf { it.exists() }

    /** Android Auto shows the app on a car's screen now. */
    val carScreen = kotlinx.coroutines.flow.MutableStateFlow(false)

    private val _free = kotlinx.coroutines.flow.MutableStateFlow<com.drivemate.app.routing.FreeDriveController?>(null)
    /** Driving with no destination, or null. */
    val free: kotlinx.coroutines.flow.StateFlow<com.drivemate.app.routing.FreeDriveController?> = _free

    /** Starts driving with no destination: the road, its limit and cameras, and no route. Nothing happens while the offline data is not there. */
    fun startFreeDrive() {
        if (starting || routing.drive.value != null || _free.value != null) return
        starting = true
        scope.launch {
            val e = gps.state.value.here
            // Off the main thread: the rules for a van or a lorry can take seconds to find in a new map.
            val engine = withContext(Dispatchers.Default) {
                if (e != null) routing.useRules(e.lat, e.lon) // the limits are then this vehicle's
                routing.freeDrive()
            }
            starting = false
            if (engine == null || routing.drive.value != null || _free.value != null) { engine?.close(); return@launch }
            routing.closePreview()
            feed.setRoute(null)
            feed.setAlternatives(null)
            feed.follow()
            drivenAway()
            _free.value = com.drivemate.app.routing.FreeDriveController(engine, voice)
            gps.feelMotion(true)
            gps.watchSignals(true)
            ContextCompat.startForegroundService(this@DriveMateApp, Intent(this@DriveMateApp, NavigationService::class.java))
        }
    }

    private var starting = false

    fun stopFreeDrive() {
        val f = _free.value ?: return
        _free.value = null
        f.close()
        if (routing.drive.value != null) return
        gps.feelMotion(false)
        gps.watchSignals(false)
        stopService(Intent(this, NavigationService::class.java))
        val e = gps.state.value.estimate
        if (settings.values.value.rememberCar && e != null && e.sure && e.speedMps < 1.5 && f.ui.value.drivenM > 500)
            leaveCar(voice.car.value.orEmpty(), SavedPlace(f.ui.value.state.road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, null)
    }

    /** The car [car] stands at [place] from now on. [accuracyM]: how far off that may be; 0 when the driver put it there. */
    fun leaveCar(car: String, place: SavedPlace, accuracyM: Double, walk: SavedPlace?) {
        val now = System.currentTimeMillis()
        settings.update { it.copy(parked = place, parkedMs = now, walkTo = walk, carsLeft = it.carsLeft + (car to com.drivemate.app.data.CarPin(car, place, now, accuracyM))) }
    }

    /**
     * Under way again. Only the pin of the car that is driven goes: the one whose Bluetooth is connected, or the one this drive starts
     * beside. A lift in somebody else's car does not lose one's own.
     */
    private fun drivenAway() {
        val v = settings.values.value
        val e = gps.state.value.here
        val car = voice.car.value
        val gone = v.carsLeft.filter { (name, p) -> (name.isNotEmpty() && name == car) || (e != null && com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, p.place.lat, p.place.lon) < 150) }.keys
        val left = v.carsLeft - gone
        if (gone.isEmpty() && v.carsLeft.isNotEmpty()) return
        val next = left.values.maxByOrNull { it.atMs }
        settings.update { it.copy(carsLeft = left, parked = next?.place, parkedMs = next?.atMs ?: 0, walkTo = null) }
    }

    /** The Bluetooth of [car] went. By itself that says little (a flat phone, a filling station); with the car standing still near the end of a drive, or on none, it is left. */
    private fun carGone(car: String) {
        if (!settings.values.value.parkOnDisconnect) return
        val e = gps.state.value.estimate ?: return
        if (!e.sure || e.speedMps > 1.0) return
        val d = routing.drive.value
        if (d != null && (d.ui.value.state?.let { !it.arrived && it.remainingM > 300 } != false)) return
        scope.launch(Dispatchers.IO) {
            val road = routing.roadAt(e.lat, e.lon, Double.NaN)
            withContext(Dispatchers.Main) { leaveCar(car, SavedPlace(road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, settings.values.value.walkTo) }
        }
    }

    /** The arrival time, to send to somebody: a line of words that gives no place and does not follow the car. Null when there is none. */
    fun arrivalWords(now: java.time.LocalTime = java.time.LocalTime.now()): String? {
        val u = routing.drive.value?.ui?.value ?: return null
        val s = u.state?.takeIf { !it.arrived } ?: return null
        val secs = s.remainingS + (u.trafficDelayS ?: 0.0)
        val said = java.time.format.DateTimeFormatter.ofPattern("HH:mm")
        return "I should arrive at about ${com.drivemate.app.ui.arrivalText(secs)}. (Worked out at ${now.format(said)}. This does not update by itself.)"
    }

    /** The driver ended it (or it was given up): nothing to carry on with. */
    fun endDrive() {
        // Stopped at the end of the way: that is where the car is left.
        val e = gps.state.value.estimate
        val u = routing.drive.value?.ui?.value
        if (settings.values.value.rememberCar && e != null && u != null && e.sure && e.speedMps < 2 && com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, u.toLat, u.toLon) < 1_500) {
            val road = u.state?.roadName.orEmpty()
            val name = routing.drive.value?.destinationName.orEmpty()
            // Not when it was right there, nor when it was a walk away: then it says little of the place.
            routing.drive.value?.asked?.let { to -> if (com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, to.lat, to.lon) in 40.0..500.0) settings.stoppedAt(to, e.lat, e.lon) }
            val walk = SavedPlace(name, "", u.toLat, u.toLon).takeIf { com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, u.toLat, u.toLon) > 60 }
            leaveCar(voice.car.value.orEmpty(), SavedPlace(road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, walk)
        }
        val d = routing.drive.value
        val to = d?.asked
        if (settings.values.value.keepTrips && d != null && to != null && d.minutes >= 1)
            book.add(com.drivemate.app.data.PastTrip(to, System.currentTimeMillis(), (u?.actualS?.let { (it / 60).toInt() } ?: d.minutes), u?.state?.arrived == true))
        routing.endDrive()
        trips.forget()
    }

    /**
     * Carries on with a drive that was cut off by a crash or a restart. Called when the app is opened on the phone or in the car, never
     * from the background, and once. Nothing is said about it: the screen shows the way on.
     */
    fun resumeTrip() {
        if (resumed || routing.drive.value != null) return
        resumed = true
        scope.launch {
            val t = withContext(Dispatchers.IO) { trips.left() } ?: return@launch
            // A fix and the offline files; a drive the driver starts meanwhile wins.
            val e = kotlinx.coroutines.withTimeoutOrNull(90_000) {
                while (gps.state.value.estimate == null || !routing.core.installed()) delay(200)
                gps.state.value.estimate
            } ?: return@launch
            if (routing.drive.value != null || routing.preview.value != null) return@launch
            // There already, or somewhere else altogether by now.
            val left = com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, t.to.lat, t.to.lon)
            val moved = com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, t.lat, t.lon)
            if (left < 80 || moved > 60_000) return@launch trips.forget()
            val v = settings.values.value
            routing.trip.value = t.options
            val on = routing.resume(t, e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN, voice, v.sectionFrom, v.sectionTo) { pts, marks, lanes -> feed.setRoute(pts, marks, lanes) }
            if (on) {
                feed.setAlternatives(null)
                feed.follow()
            } else if (routing.trip.value === t.options) routing.trip.value = null
        }
    }

    fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    fun startGpsIfAllowed() {
        if (!hasLocation()) return
        gps.recorder = if (settings.values.value.recordDrives) TraceRecorder(File(filesDir, TraceRecorder.DIR)) else null
        gps.start()
    }

    /** Cameras and lanes: the ones that came with the routing data, else the ones in the app. */
    private fun loadRoadside() {
        Navigation.setRoadside(Navigation.roadsideText(assets, routing.core.folder))
        com.drivemate.app.engine.Charging.load(assets, routing.core.folder)
        com.drivemate.app.engine.Doors.load(assets, routing.core.folder)
        terrain()?.let(com.drivemate.app.engine.Planner::terrain)
    }

    fun reloadMaps() {
        scope.launch(Dispatchers.IO) {
            val files = mapPacks.installedFiles()
            feed.loadFiles(files)
            com.drivemate.app.engine.Engine.version  // loads the native library
            com.drivemate.app.engine.Navigation.setMapFiles(files.map { it.absolutePath })
        }
    }

    /** Live traffic (online, with a TomTom key): every 3 minutes, soon after a new route, and soon again when there was no answer. */
    private suspend fun trafficLoop(d: com.drivemate.app.routing.DriveController) {
        var lastRoute: DoubleArray? = null
        var lastFetch = 0L
        var failed = false
        var factsFor: DoubleArray? = null
        while (true) {
            val pts = d.routePoints()
            val now = SystemClock.elapsedRealtime()
            val newRoute = lastRoute == null || !pts.contentEquals(lastRoute)
            // Close to the end there is nothing left to know. A run of new routes (a car park) is not a run of requests.
            val worth = (d.ui.value.state?.remainingM ?: 1e9) > 1_500 && d.ui.value.state?.arrived != true
            val since = now - lastFetch
            val due = if (newRoute) lastFetch == 0L || since > 20_000 else since > (if (failed) 45_000L else 180_000L * online.use.stretch(com.drivemate.app.online.KeyUse.Service.Incidents))
            if (online.canTrouble && worth && due) {
                lastRoute = pts
                lastFetch = now
                val along = d.alongM()
                val rest = restOfRoute(pts, along)
                val t = if (rest.size >= 4) withContext(Dispatchers.IO) { online.traffic(rest) } else null
                failed = t == null && online.canTraffic
                // Limits and lanes do not change on a drive: once for each route.
                if (rest.size >= 4 && (factsFor == null || !pts.contentEquals(factsFor))) {
                    val facts = withContext(Dispatchers.IO) { online.roadFacts(rest)?.let { TrafficLayer.layFacts(pts, it, online.roadsToCompare(rest)) } }
                    if (facts != null && routing.drive.value === d) {
                        d.setRoadFacts(pts, facts)
                        factsFor = pts
                    }
                }
                val laid = if (rest.size >= 4) withContext(Dispatchers.Default) {
                    routing.learnTrouble(rest, whole = false)?.let { TrafficLayer.layIncidents(pts, it) }
                } else null
                if (routing.drive.value === d) d.useLive()
                if (routing.drive.value === d && laid != null) d.setIncidents(pts, laid)
                if (routing.drive.value === d && pts.contentEquals(d.routePoints())) {
                    d.setTraffic(pts, t, along, SystemClock.elapsedRealtime())
                    if (t != null || !d.hasTraffic) feed.setTraffic(if (t == null) DoubleArray(0) else TrafficLayer.lay(pts, t))
                }
                // Is there a better way now? Asked of the driver, never done for them.
                val from = d.placeToAsk(System.currentTimeMillis())
                if (from != null && laid != null && rest.size >= 4) {
                    val ui = d.ui.value
                    val ahead = laid.toList().chunked(5).filter { it[0] > d.alongM() }.flatten().toDoubleArray()
                    val stop = d.stops()
                    val f = withContext(Dispatchers.Default) {
                        routing.fasterWay(from, doubleArrayOf(ui.toLat, ui.toLon), stop, d.avoid, rest, t,
                            TrafficLayer.closed(ahead), System.currentTimeMillis(), settings.values.value.let { if (it.rerouting == com.drivemate.app.data.Rerouting.Manual) 0 else it.fasterFromMin })
                    }
                    if (f != null && routing.drive.value === d && pts.contentEquals(d.routePoints())) {
                        val at = System.currentTimeMillis()
                        if (settings.values.value.rerouting == com.drivemate.app.data.Rerouting.Auto) {
                            d.taken(at)
                            if (d.replanNow()) d.notice(if (f.closed) "The road is closed ahead. Going round it." else "Going a faster way. It saves about ${((f.savesS ?: 0.0) / 60).toInt()} minutes.", at)
                        } else d.offer(f.copy(untilMs = at + 30_000), at)
                    }
                }
            } else if (!online.canTrouble && lastRoute != null) {
                lastRoute = null
                withContext(Dispatchers.Default) { routing.goRound(emptyList()) } // only what the driver has blocked
                d.useLive()
                d.clearTraffic()
                d.setIncidents(d.routePoints(), DoubleArray(0))
                feed.setTraffic(DoubleArray(0))
            }
            delay(5_000)
        }
    }

    /** What the app did during a drive, for looking at faults: only when recording is on, and only on this phone. */
    private val driveLog by lazy { com.drivemate.app.diagnostics.DriveLog(File(filesDir, TraceRecorder.DIR)).also { log -> voice.asked = { log.event("Said: $it") }; voice.fate = { line, what -> if (what != com.drivemate.app.voice.Voice.Fate.Finished) log.event("${what.name}: $line") } } }

    private fun battery(): Int = getSystemService(android.os.BatteryManager::class.java)?.getIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CAPACITY)?.takeIf { it in 0..100 } ?: -1

    /** The times said against the times it took. */
    val contacts by lazy { com.drivemate.app.data.Contacts(this) }
    val book by lazy { com.drivemate.app.data.TripBook(this) }
    val arrivals by lazy { com.drivemate.app.data.ArrivalLog(this) }

    private var weatherJob: Job? = null
    @Volatile private var movedAt = 0L

    /** Whether the car moved in the last five minutes: a stop at the lights is not being parked. */
    private fun moved(): Boolean {
        val e = gps.state.value.estimate
        val now = SystemClock.elapsedRealtime()
        if (e != null && e.speedMps > 3) movedAt = now
        return movedAt > 0 && now - movedAt < 5 * 60_000
    }

    /** The weather ahead: at the start, every half hour, and for a new route that goes somewhere else. */
    private suspend fun weatherLoop(d: com.drivemate.app.routing.DriveController) {
        var askedFor: DoubleArray? = null
        var asked = 0L
        while (true) {
            val s = d.ui.value.state
            val now = SystemClock.elapsedRealtime()
            val pts = d.routePoints()
            val other = askedFor?.let { !it.contentEquals(pts) && TrafficLayer.newRoadM(it, pts) > 10_000 } ?: true
            if (settings.values.value.weather && s != null && !s.arrived && s.remainingM > 3_000 && (asked == 0L || now - asked > 30 * 60_000 || (other && now - asked > 60_000))) {
                asked = now
                askedFor = pts
                val w = routing.weather(pts, d.alongM(), s.remainingS)
                if (routing.drive.value === d) d.setWeather(w)
            } else if (!settings.values.value.weather) d.setWeather(null)
            delay(10_000)
        }
    }

    /** Colours for the roads around the car, wherever there is trouble: on a drive, or while the app is on screen. */
    private suspend fun roadTrafficLoop() {
        val roads = com.drivemate.app.online.RoadTraffic(SystemClock::elapsedRealtime, online::roadTraffic) { online.use.stretch(com.drivemate.app.online.KeyUse.Service.Tiles) }
        while (true) {
            val e = gps.state.value.here
            if (!online.canTraffic) {
                roads.clear()
                feed.setRoadTraffic(DoubleArray(0))
            } else if (e != null && (onScreen.value || routing.drive.value != null)) {
                feed.setRoadTraffic(withContext(Dispatchers.IO) { roads.refresh(e.lat, e.lon) })
            }
            delay(20_000)
        }
    }

    /** The route from [alongM] to its end, as lat, lon, ... (what traffic is asked for). */
    private fun restOfRoute(pts: DoubleArray, alongM: Double): DoubleArray {
        var done = 0.0
        val n = pts.size / 2
        for (i in 1 until n) {
            val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_320.0
            val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_320.0 * Math.cos(Math.toRadians(pts[2 * i]))
            done += Math.hypot(dx, dy)
            if (done >= alongM) return pts.copyOfRange(2 * (i - 1), pts.size)
        }
        return DoubleArray(0)
    }
}

private val POSTCODE = Regex("[A-Z]{1,2}[0-9][A-Z0-9]? ?[0-9][A-Z]{2}", RegexOption.IGNORE_CASE)
