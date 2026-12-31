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
import kotlinx.coroutines.flow.map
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
    lateinit var quietDrive: QuietDrive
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
    private val news = LiveNews(this)
    /** Where each car was left. */
    internal val cars = ParkedCars(this)
    /** A pretend drive, when the car asks for one. */
    val test = TestDrive { e -> moved(e, 5.0) }
    private var trafficJob: Job? = null
    private var noticeJob: Job? = null
    private var testJob: Job? = null
    private var keepJob: Job? = null
    private var resumed = false
    /** DriveMate is on the phone's screen: only then, or on a drive, is traffic fetched. */
    val onScreen = kotlinx.coroutines.flow.MutableStateFlow(false)

    override fun onCreate() {
        super.onCreate()
        com.drivemate.app.data.CrashLog.install(this)
        scope.launch(Dispatchers.IO) { com.drivemate.app.data.ExitLog.read(this@DriveMateApp) }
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
            onLearned = { r -> if (!test.on) settings.update { it.copy(driveRatios = (it.driveRatios + r).takeLast(20)) } }, onArrived = { d -> if (!test.on) scope.launch(Dispatchers.IO) { arrivals.add(d) } })
        voice = Voice(this, carSound = { settings.values.value.sound(it) }, pauseSpeech = { settings.values.value.pausePodcasts }, inCalls = { settings.values.value.inCalls }, projecting = { carScreen.value })
        music = com.drivemate.app.voice.Music(this)
        quietDrive = QuietDrive(this)
        dashcam = com.drivemate.app.dashcam.Dashcam(this, scope,
            choice = { settings.values.value.let { com.drivemate.app.dashcam.Dashcam.Choice(it.dashcam, it.dashcamGb, it.dashcamSound) } },
            driving = { routing.drive.value.let { it != null && it.ui.value.state?.arrived != true } }, onScreen = { onScreen.value })
        val knock = com.drivemate.app.dashcam.Knock(getSystemService(android.hardware.SensorManager::class.java)) { dashcam.keep() }
        scope.launch { dashcam.state.map { it.filming }.distinctUntilChanged().collect { knock.watch(it && settings.values.value.dashcamKnock) } }
        trips = TripKeeper(this)
        texts = com.drivemate.app.routing.TripTexts(this)
        friends = com.drivemate.app.routing.SharedHazards(this)
        reports = com.drivemate.app.online.SharedReports { settings.values.value.let { v -> if (v.shareReports && !v.offlineOnly) v.reportsServer else "" } }
        sunlight = com.drivemate.app.ui.theme.Sunlight(this)
        control = com.drivemate.app.voice.VoiceControl(this, scope)
        blocks = com.drivemate.app.routing.RoadBlocks(this)
        routing.blocked = blocks::incidents
        routing.wantsWeather = { settings.values.value.let { it.weather && !it.offlineOnly } }
        routing.wantsLandmarks = { settings.values.value.landmarks }
        routing.avoidNow = { choices().avoid }
        routing.lastStop = { p -> settings.values.value.stoppedAt.firstOrNull { it.place.samePlace(p) } }
        // Android Auto comes and goes: directions on "Car speakers" follow it.
        runCatching { androidx.car.app.connection.CarConnection(this).type.observeForever { carScreen.value = it == androidx.car.app.connection.CarConnection.CONNECTION_TYPE_PROJECTION } }
        scope.launch {
            var was: String? = null
            voice.car.collect { now ->
                val gone = was
                was = now
                if (gone != null && now == null) cars.gone(gone)
            }
        }
        routing.vehicle = { choices().vehicle }
        scope.launch(Dispatchers.IO) { com.drivemate.app.engine.RoadRules.load(assets); while (!routing.core.installed()) delay(5_000); routing.bindRules() }
        com.drivemate.app.map.Heat.watch(this)
        // The dots before the first road and after the last, and the ways into the car park: from the preview on, and as long as the drive lasts.
        scope.launch {
            var last = com.drivemate.app.map.Ends.NONE
            kotlinx.coroutines.flow.combine(routing.preview, routing.drive) { p, d -> p to d }.collect { (p, d) ->
                if (p?.plan != null) last = p.ends else if (p == null && d == null) last = com.drivemate.app.map.Ends.NONE
                feed.setEnds(last)
            }
        }
        // The building driven to stands out; not for a postcode, which is many houses.
        scope.launch {
            routing.drive.collect { d ->
                val u = d?.ui?.value
                if (u == null || POSTCODE.matches(d.destinationName.trim())) feed.setTarget(Double.NaN, Double.NaN) else (d.asked ?: com.drivemate.app.data.SavedPlace("", "", u.toLat, u.toLon)).let { feed.setTarget(it.lat, it.lon) }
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
        }, trust = com.drivemate.app.update.ListTrust(this), search = routing.searchData, onNewSearch = routing::reopenSearch)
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
                voice.more = it.reaction.more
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
                voice.sounds = it.turnSound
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
        // The icon's own menu and the widget know Home, Work, the car and the next drive.
        scope.launch {
            kotlinx.coroutines.flow.combine(settings.values.map { Triple(it.home, it.work, it.parked) }.distinctUntilChanged(), book.all) { _, _ -> }.collectLatest {
                withContext(Dispatchers.IO) { Shortcuts.update(this@DriveMateApp, settings.values.value); LeaveWidget.refresh(this@DriveMateApp) }
            }
        }
        // Fuel prices: the kept list at once; a newer one while the app is in use and the driver allows it.
        scope.launch(Dispatchers.IO) {
            fuel.readKept()
            while (true) {
                val v = settings.values.value
                if (v.fuelPrices && !v.offlineOnly && v.vehicle.kind != com.drivemate.app.data.VehicleKind.Electric && (onScreen.value || routing.drive.value != null) && (!v.wifiOnly || routing.core.onWifi())) fuel.refresh()
                delay(60_000)
            }
        }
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
                if (d == null || !test.on) moved(e, st.rawAccuracyM ?: Double.NaN)
            }
        }
        scope.launch { news.roads() }
        scope.launch { DriveCare(this@DriveMateApp).loop() }
        // While driving: keep going with the screen off (foreground service), and live traffic.
        scope.launch {
            routing.drive.collect { d ->
                gps.feelMotion(d != null)
                quietDrive.begin(d != null && settings.values.value.quietDrive)
                dashcam.drive(d != null)
                gps.watchSignals(d != null)
                if (d != null && settings.values.value.recordDrives) driveLog.start() else driveLog.stop()
                if (d != null) lastMinutes.start() else lastMinutes.stop()
                tally?.done(System.currentTimeMillis())?.let { t -> scope.launch(Dispatchers.IO) { record.add(t) } }
                tally = if (d != null && !test.on && settings.values.value.drivingRecord) com.drivemate.app.data.DrivingRecord.Tally() else null
                trafficJob?.cancel()
                noticeJob?.cancel()
                testJob?.cancel()
                keepJob?.cancel()
                weatherJob?.cancel()
                if (d == null) {
                    com.drivemate.app.data.Passenger.set(false)
                    if (settings.values.value.knownRoads) scope.launch(Dispatchers.IO) { knownTurns.save() }
                    drivenSince?.let { at -> if (reviews.waiting.any { it.timeMs == at }) toReview.value = at }
                    drivenSince = null
                    texts.end(arrived = false)
                    music.stop()
                    if (_free.value == null) stopService(Intent(this@DriveMateApp, NavigationService::class.java))
                    scope.launch(Dispatchers.IO) { delay(3_000); PayLater.due(this@DriveMateApp) }
                    return@collect
                }
                ContextCompat.startForegroundService(this@DriveMateApp, Intent(this@DriveMateApp, NavigationService::class.java))
                val startMs = System.currentTimeMillis()
                drivenSince = startMs
                DriveNotice.going(this@DriveMateApp)
                toReview.value = null
                stopFreeDrive()
                if (!test.on) cars.drivenAway()
                d.onCharge = { charge -> if (!test.on) scope.launch(Dispatchers.IO) { PayLater.drove(this@DriveMateApp, charge) } }
                if (!test.on && settings.values.value.knownRoads) {
                    d.knows(withContext(Dispatchers.IO) { knownTurns.known() })
                    d.onTurn = { t -> knownTurns.made(t, java.time.LocalDate.now().toEpochDay()) }
                }
                d.onLanes = feed::setLanes
                d.onMarkers = feed::setMarkers
                d.onAhead = feed::setDiffers
                d.onDifferences = { reviews.driven(startMs, it, routing.core.mapDate) }
                trafficJob = scope.launch { news.traffic(d) }
                keepJob = scope.launch { if (!test.on) keepLoop(d, startMs) }
                testJob = scope.launch { test.run(d) }
                // The next turn, on the lock screen and in the status bar: once a second at the most, and only when it says something else.
                noticeJob = scope.launch {
                    var was: DriveNotice.Words? = null
                    while (true) {
                        val now = DriveNotice.words(d.ui.value, d.destinationName)
                        if (now != was) DriveNotice.update(this@DriveMateApp, now)
                        was = now
                        delay(1_000)
                    }
                }
                weatherJob?.cancel()
                weatherJob = scope.launch { news.weather(d) }
                if (settings.values.value.musicStrip) music.start()
            }
        }
    }

    /** The car is here now, by the GPS or by a test drive: told to the drive, if there is one, and to the maps. */
    private suspend fun moved(e: com.drivemate.app.engine.GpsFilter.Estimate, rawAccuracyM: Double) {
        com.drivemate.app.data.Passenger.moved(e.speedMps, e.tSeconds)
        val d = routing.drive.value
        if (d != null) {
            d.estimate(e, System.currentTimeMillis())
            if (routing.drive.value !== d) return // it has ended meanwhile
            tally?.add(e.tSeconds, e.speedMps, d.ui.value.overLimit, !e.coasting)
            val phone = com.drivemate.app.diagnostics.DriveLog.Phone(
                com.drivemate.app.map.FrameStats.fps, com.drivemate.app.map.FrameStats.worstMs, com.drivemate.app.map.Heat.level, battery(),
                com.drivemate.app.map.FrameStats.answerMs, if (driveLog.on) com.drivemate.app.map.Tidying.count() else null, phoneMap.cameraMode.name)
            driveLog.put(d.ui.value, e.lat, e.lon, rawAccuracyM, phone)
            lastMinutes.put(d.ui.value, e.lat, e.lon, rawAccuracyM, phone)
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
                return
            }
        }
        val f = _free.value
        if (d == null && f != null) {
            f.onEstimate(e)
            val s = f.ui.value.state
            // On the road when it is known which one, else where the GPS says.
            feed.updateCar(e.tSeconds, if (s.sure) s.lat else e.lat, if (s.sure) s.lon else e.lon, e.speedMps, e.headingDeg, false, 0.0, limitMph = s.limitMph)
            return
        }
        feed.updateCar(e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, false, 0.0)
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
        d.off { useLive(); replanNow(com.drivemate.app.data.Why.BLOCKED) }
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

    /** Puts the stops in the quickest order; what came of it, in words. */
    suspend fun bestOrder(): String {
        val d = routing.drive.value ?: return ""
        val was = d.ui.value.stops
        val (stops, savesS) = routing.bestOrder(d) ?: return "This is the quickest order"
        if (routing.drive.value !== d || d.ui.value.stops != was) return ""
        return d.off { setStops(stops) } ?: "Saves about ${maxOf(1, (savesS / 60).toInt())} min"
    }

    /** Takes the last block back. The route stays as it is: it is a good one still, and the old one is offered if it saves time. */
    fun undoBlock() {
        blocks.undo()
        scope.launch {
            withContext(Dispatchers.Default) { routing.goRound(routing.trouble.current()) }
            routing.drive.value?.let { d -> d.off { useLive() } }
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
            cars.drivenAway()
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
            cars.leave(voice.car.value.orEmpty(), SavedPlace(f.ui.value.state.road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, null)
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
        if (!test.on && settings.values.value.rememberCar && e != null && u != null && e.sure && e.speedMps < 2 && com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, u.toLat, u.toLon) < 1_500) {
            val road = u.state?.roadName.orEmpty()
            val name = routing.drive.value?.destinationName.orEmpty()
            // Not when it was right there, nor when it was a walk away: then it says little of the place.
            routing.drive.value?.asked?.let { to -> if (com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, to.lat, to.lon) in 40.0..500.0) settings.stoppedAt(to, e.lat, e.lon) }
            val walk = SavedPlace(name, "", u.toLat, u.toLon).takeIf { com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, u.toLat, u.toLon) > 60 }
            cars.leave(voice.car.value.orEmpty(), SavedPlace(road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, walk)
        }
        val d = routing.drive.value
        val to = d?.asked
        if (!test.on && settings.values.value.keepTrips && d != null && to != null && d.minutes >= 1)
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
        Navigation.setRoadside(assets, routing.core.folder, File(noBackupFilesDir, "spots.bin"), packageManager.getPackageInfo(packageName, 0).lastUpdateTime)
        com.drivemate.app.engine.Charging.load(assets, routing.core.folder)
        com.drivemate.app.engine.Doors.load(assets, routing.core.folder)
        feed.setCarParks(com.drivemate.app.engine.CarParks.load(this, routing.core.folder))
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

    /** What the app did during a drive, for looking at faults: only when recording is on, and only on this phone. */
    private val driveLog by lazy { com.drivemate.app.diagnostics.DriveLog(File(filesDir, TraceRecorder.DIR)).also { log ->
        voice.asked = { log.event("Said: $it"); lastMinutes.event("Said: $it") }
        voice.fate = { line, what -> if (what != com.drivemate.app.voice.Voice.Fate.Finished) { log.event("${what.name}: $line"); lastMinutes.event("${what.name}: $line") } }
    } }

    /** The last two minutes of a drive, in memory only, for "That was wrong". */
    private val lastMinutes by lazy { com.drivemate.app.diagnostics.DriveLog(File(filesDir, TraceRecorder.DIR), seconds = 120) }

    /** The driver says that a direction was wrong: the last two minutes are kept on this phone, to look at again. What was done, in words. */
    fun thatWasWrong(kind: String): String =
        if (lastMinutes.keep("Driver: that was wrong" + if (kind.isBlank()) "" else ". $kind")) "Kept. It is in Settings, under Offline Maps & System, Look at recorded drives".also { if (kind.isBlank()) routing.drive.value?.tell("Kept") }
        else "Nothing to keep yet"

    /** What fuel costs, for the whole UK at once. */
    val fuel by lazy { com.drivemate.app.online.FuelPrices(filesDir) }

    /** About what a way costs in fuel, in pounds, and in words with its charges. Null until the driver has given the miles to the gallon. */
    fun fuelPounds(o: com.drivemate.app.engine.Planner.Option): Double? = usualPence(o)?.let { com.drivemate.app.data.JourneyCost.fuel(o.metres, choices().vehicle.mpg, it) }
    fun costWords(o: com.drivemate.app.engine.Planner.Option): String? = usualPence(o)?.let { com.drivemate.app.data.JourneyCost.words(o, choices().vehicle.mpg, it) }
    private fun usualPence(o: com.drivemate.app.engine.Planner.Option): Double? = choices().let { v ->
        if (v.vehicle.mpg <= 0 || !v.fuelPrices || v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric || o.points.size < 2) null else fuel.usual(o.points[0], o.points[1], v.vehicle.fuel)
    }

    /** The price of the driver's fuel at a place of the map, or null: electric cars need none. */
    fun fuelPence(lat: Double, lon: Double): Double? = settings.values.value.let { v ->
        if (!v.fuelPrices || v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric) null else fuel.pence(lat, lon, v.vehicle.fuel)
    }

    internal fun battery(): Int = getSystemService(android.os.BatteryManager::class.java)?.getIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CAPACITY)?.takeIf { it in 0..100 } ?: -1

    /** The times said against the times it took. */
    val contacts by lazy { com.drivemate.app.data.Contacts(this) }
    val book by lazy { com.drivemate.app.data.TripBook(this) }
    val arrivals by lazy { com.drivemate.app.data.ArrivalLog(this) }

    val record by lazy { com.drivemate.app.data.DrivingRecord(File(filesDir, "driving.jsonl")) }
    /** Turns made on several days, for saying less there. */
    val knownTurns by lazy { com.drivemate.app.data.KnownTurns(File(filesDir, "turns.txt")) }
    private var tally: com.drivemate.app.data.DrivingRecord.Tally? = null

    private var weatherJob: Job? = null
    @Volatile private var movedAt = 0L

    /** Whether the car moved in the last five minutes: a stop at the lights is not being parked. */
    private fun moved(): Boolean {
        val e = gps.state.value.estimate
        val now = SystemClock.elapsedRealtime()
        if (e != null && e.speedMps > 3) movedAt = now
        return movedAt > 0 && now - movedAt < 5 * 60_000
    }

}

private val POSTCODE = Regex("[A-Z]{1,2}[0-9][A-Z0-9]? ?[0-9][A-Z]{2}", RegexOption.IGNORE_CASE)
