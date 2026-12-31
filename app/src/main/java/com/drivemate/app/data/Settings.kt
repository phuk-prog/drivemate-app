package com.drivemate.app.data

import android.content.Context
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.voice.CarSound
import com.drivemate.app.voice.InCalls
import com.drivemate.app.voice.Output
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject

/** A place the driver can go to again: Home, Work, or a recent destination. */
data class SavedPlace(val name: String, val area: String, val lat: Double, val lon: Double) {
    fun toJson(): JSONObject = JSONObject().put("name", name).put("area", area).put("lat", lat).put("lon", lon)

    /**
     * The same place to the driver: the same spot, or the same name in the same area or within 100 m (the area can be
     * blank at first and filled in later, and the online spot is not quite the offline one).
     */
    fun samePlace(o: SavedPlace): Boolean = (lat == o.lat && lon == o.lon) || (name.equals(o.name, ignoreCase = true) &&
        (area.equals(o.area, ignoreCase = true) || com.drivemate.app.ui.near(lat, lon, o.lat, o.lon) < 100))

    companion object {
        /** Throws when it is damaged. A spot that is not on the map counts as damaged: it could not be saved again. */
        fun fromJson(o: JSONObject) = SavedPlace(o.getString("name"), o.optString("area"), o.getDouble("lat"), o.getDouble("lon"))
            .also { require(it.lat in -90.0..90.0 && it.lon in -180.0..180.0) }
    }
}

/** Where a car was left. [accuracyM]: how far off that may be, 0 when the driver put it there by hand. */
data class CarPin(val car: String, val place: SavedPlace, val atMs: Long, val accuracyM: Double) {
    fun toJson(): JSONObject = JSONObject().put("place", place.toJson()).put("at", atMs).put("acc", accuracyM)
}

/** Going to [place], the car was left at [lat], [lon]: worth offering the next time. */
data class StoppedAt(val place: SavedPlace, val lat: Double, val lon: Double) {
    fun toJson(): JSONObject = JSONObject().put("place", place.toJson()).put("lat", lat).put("lon", lon)

    companion object {
        fun fromJson(o: JSONObject) = StoppedAt(SavedPlace.fromJson(o.getJSONObject("place")), o.getDouble("lat"), o.getDouble("lon")).also { require(it.lat in -90.0..90.0 && it.lon in -180.0..180.0) }
    }
}

/** The driver's settings and places, kept on the phone only. */
class Settings(context: Context) {
    data class Values(
        val theme: ThemeChoice = ThemeChoice.Auto,
        val voice: Boolean = true,
        /** Of the spoken directions only what has to be heard. */
        val brief: Boolean = false,
        /** No directions, only what warns: cameras, lower limits, sharp bends, trouble ahead. */
        val alertsOnly: Boolean = false,
        /** How loud directions are, in hundredths of the phone's own volume for them. */
        val voiceVolume: Int = 100,
        /** From when on a speed is too fast. */
        val speedWarning: SpeedWarning = SpeedWarning.AtLimit,
        /** On the phone's driving screens. */
        val showSpeed: Boolean = true, val showLimit: Boolean = true,
        val mapView: MapView = MapView.Tilted,
        val screenStyle: ScreenStyle = ScreenStyle.Standard,
        /** A faster way is offered when it saves this many minutes; 0: only round a closed road. */
        /** The driver's own time to react. */
        val reaction: Reaction = Reaction.Usual,
        /** Fewer words at turns made on several days ([KnownTurns]). Only when asked for: it means remembering them. */
        val knownRoads: Boolean = false,
        val fasterFromMin: Int = 3,
        val rerouting: Rerouting = Rerouting.Ask,
        val carIcon: CarIcon = CarIcon.Arrow,
        val layers: MapLayers = MapLayers(),
        /** Remembers where drives went. */
        val keepTrips: Boolean = false,
        /** Warnings the driver does not want. */
        val quiet: Set<Alert> = emptySet(),
        /** The voice of the phone that says directions, by Android's name for it; "": Android's own choice. */
        val speaker: String = "",
        /** Maps and routing data never start to come over mobile data. */
        val wifiOnly: Boolean = false,
        /** Places kept by the driver, the newest first. */
        val favourites: List<SavedPlace> = emptyList(),
        /** Kilometres and metres instead of miles and yards. Speeds stay in mph. */
        val kilometres: Boolean = false,
        /** Less movement of the map itself. */
        val calmMap: Boolean = false,
        /** Nothing goes over the internet but the map downloads the driver starts. */
        val offlineOnly: Boolean = false,
        /** What a key may be used for: each its own yes. */
        val onlineTraffic: Boolean = true, val onlineSearch: Boolean = true, val onlineChargers: Boolean = true,
        /** Remember where the car is left at the end of a drive. */
        val rememberCar: Boolean = true,
        /** And also when its Bluetooth goes while it stands still. Only when asked for. */
        val parkOnDisconnect: Boolean = false,
        /** Cars that ask, when they connect, whether to open DriveMate; by their Bluetooth names. */
        val askWhenConnected: Set<String> = emptySet(),
        /** What the way that comes first is chosen for. */
        val goal: RouteGoal = RouteGoal.Quickest,
        /** Say so after two hours without a break. */
        val breakReminder: Boolean = true,
        /** Where the car was left the last time at places driven to. */
        val stoppedAt: List<StoppedAt> = emptyList(),
        val ev: EvRange = EvRange(),
        /** Where each car was left, by its Bluetooth name; "" when there was none. */
        val carsLeft: Map<String, CarPin> = emptyMap(),
        /** Testing: keep a CSV of raw GPS fixes while the app runs (see TraceRecorder). Off by default. */
        val recordDrives: Boolean = false,
        val setupDone: Boolean = false,
        val addresses: List<SavedPlace> = emptyList(),
        val sectionFrom: SavedPlace? = null,
        val sectionTo: SavedPlace? = null,
        val avoidMotorways: Boolean = false,
        val avoidTolls: Boolean = false,
        val avoidFerries: Boolean = false,
        /** Tracks, gravel and the like. */
        val avoidUnpaved: Boolean = false,
        /** Right turns over a main road without traffic lights count against a way. */
        val avoidHard: Boolean = false,
        val home: SavedPlace? = null,
        val work: SavedPlace? = null,
        val recents: List<SavedPlace> = emptyList(),
        /** The last drives, each its real time over ours, for better arrival times. Nothing about where or when. */
        val driveRatios: List<Double> = emptyList(),
        /** Online extras: the driver's own keys, kept on this phone only. Empty: offline only. */
        val tomtomKey: String = "",
        val hereKey: String = "",
        /** National Highways: closed motorways and A roads in England. */
        val highwaysKey: String = "",
        /** Sound: how each car likes its directions, by its Bluetooth name; "" is the phone by itself. */
        val cars: Map<String, CarSound> = emptyMap(),
        val pausePodcasts: Boolean = true,
        val inCalls: InCalls = InCalls.Silent,
        /** The strip with the music's name and buttons on the driving screen. */
        val musicStrip: Boolean = false,
        /** Do Not Disturb for as long as a drive lasts: nothing comes up over the turn card. */
        val quietDrive: Boolean = false,
        /** Night on true black; and Day with more contrast when the sun is on the screen. */
        val blackNight: Boolean = false,
        val sunTheme: Boolean = true,
        /** Hairpins said aloud; on the screen they always are. */
        val sayBends: Boolean = true,
        /** Two soft notes before the last call for a turn, two firm ones before a danger. */
        val turnSound: Boolean = true,
        /** "After the petrol station, turn left". What a place is, never its name. */
        val landmarks: Boolean = true,
        /** The driving screen shows less the nearer the turn is, and the turn larger. */
        val nearTurn: Boolean = true,
        /** Speed cameras ahead, on the screen and aloud. */
        val cameraWarnings: Boolean = true,
        val hudMirrored: Boolean = false,
        val vehicle: Vehicle = Vehicle(),
        /** Fetches the list of fuel prices for the whole UK; it needs no key and tells nobody where the phone is. */
        val fuelPrices: Boolean = true,
        /** Reminds of crossings and zones that have to be paid afterwards. */
        val payReminders: Boolean = true,
        /** Keeps how each drive went, in figures and without places. */
        val drivingRecord: Boolean = false,
        /** Says when the road runs into a low sun. */
        val sunWarnings: Boolean = true,
        /** A hard knock keeps the dashcam's last minutes. */
        val dashcamKnock: Boolean = true,
        /** Weather warnings for the route: online, so only when asked for. */
        val weather: Boolean = false,
        /** Crashes and closures in London from TfL: online, so only when asked for. */
        val londonNews: Boolean = false,
        /** The server for reports shared with other drivers; blank: none, and nothing is shared. */
        val reportsServer: String = "",
        val shareReports: Boolean = false,
        /** Where the car was left, and when; null once it is driven again. */
        val parked: SavedPlace? = null, val parkedMs: Long = 0,
        /** Where the drive was going, when the car was left a walk away from it; null once there. */
        val walkTo: SavedPlace? = null,
        /** Films the road during a drive, on this phone only: how much space it may use, and whether with sound. */
        val dashcam: Boolean = false, val dashcamGb: Int = 2, val dashcamSound: Boolean = false,
    ) {
        /** The car left last. */
        val pin: CarPin? get() = carsLeft.values.maxByOrNull { it.atMs }

        fun sound(car: String?): CarSound = cars[car.orEmpty()] ?: CarSound()

        val pace: Double get() = if (driveRatios.isEmpty()) 1.0 else com.drivemate.app.engine.Engine.learnedPace(driveRatios)
        /** For the engine: 1 motorways, 2 tolls, 4 ferries, 8 unpaved roads, and what the way is chosen for ([RouteGoal.bit]). */
        val avoid: Int get() = (if (avoidMotorways) 1 else 0) or (if (avoidTolls) 2 else 0) or (if (avoidFerries) 4 else 0) or (if (avoidUnpaved) 8 else 0) or (if (avoidHard) EASY_BIT else 0) or goal.bit or
            (if (goal == RouteGoal.LeastFuel && vehicle.kind == VehicleKind.Electric) ELECTRIC_BIT else 0)
    }

    private val prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    private val _values = MutableStateFlow(load())
    val values: StateFlow<Values> = _values.asStateFlow()

    // Saves again on start, so keys stored before encryption were added get sealed too.
    init { update { it } }

    private fun load(): Values {
        fun place(key: String) = prefs.getString(key, null)?.let { runCatching { SavedPlace.fromJson(JSONObject(it)) }.getOrNull() }
        // One damaged place is left out; the rest of the list is kept.
        fun places(key: String): List<SavedPlace> {
            val a = runCatching { JSONArray(prefs.getString(key, null) ?: "[]") }.getOrNull() ?: return emptyList()
            return (0 until a.length()).mapNotNull { i -> runCatching { SavedPlace.fromJson(a.getJSONObject(i)) }.getOrNull() }
        }
        val recents = places("recents").fold(emptyList<SavedPlace>()) { kept, p -> if (kept.any(p::samePlace)) kept else kept + p }
        return Values(
            theme = runCatching { ThemeChoice.valueOf(prefs.getString("theme", "Auto")!!) }.getOrDefault(ThemeChoice.Auto),
            addresses = places("addresses"),
            setupDone = prefs.getBoolean("setupDone", prefs.contains("voice")),
            voice = prefs.getBoolean("voice", true),
            recordDrives = prefs.getBoolean("recordDrives", false),
            alertsOnly = prefs.getBoolean("alertsOnly", false), voiceVolume = prefs.getInt("voiceVolume", 100).coerceIn(10, 100),
            speedWarning = runCatching { SpeedWarning.valueOf(prefs.getString("speedWarning", "AtLimit")!!) }.getOrDefault(SpeedWarning.AtLimit),
            screenStyle = runCatching { ScreenStyle.valueOf(prefs.getString("screenStyle", "Standard")!!) }.getOrDefault(ScreenStyle.Standard),
            keepTrips = prefs.getBoolean("keepTrips", false),
            carIcon = runCatching { CarIcon.valueOf(prefs.getString("carIcon", "Arrow")!!) }.getOrDefault(CarIcon.Arrow),
            layers = MapLayers(prefs.getBoolean("layerTraffic", true), prefs.getBoolean("layerBuildings", true), prefs.getBoolean("layerHills", true), prefs.getBoolean("layerCameras", true), prefs.getBoolean("layerSatellite", false), prefs.getBoolean("layerDiffers", true), prefs.getBoolean("layerImmersive", true),
                prefs.getBoolean("layerStreets", true), prefs.getBoolean("layerPlaces", true), prefs.getBoolean("layerLimits", true)),
            landmarks = prefs.getBoolean("landmarks", true), nearTurn = prefs.getBoolean("nearTurn", true), fuelPrices = prefs.getBoolean("fuelPrices", true), payReminders = prefs.getBoolean("payReminders", true),
            drivingRecord = prefs.getBoolean("drivingRecord", false), sunWarnings = prefs.getBoolean("sunWarnings", true), dashcamKnock = prefs.getBoolean("dashcamKnock", true),
            rerouting = runCatching { Rerouting.valueOf(prefs.getString("rerouting", "Ask")!!) }.getOrDefault(Rerouting.Ask),
            quiet = Alert.entries.filter { it.name in prefs.getStringSet("quietAlerts", emptySet()).orEmpty() }.toSet(), speaker = prefs.getString("speaker", "").orEmpty(),
            showSpeed = prefs.getBoolean("showSpeed", true), showLimit = prefs.getBoolean("showLimit", true),
            mapView = runCatching { MapView.valueOf(prefs.getString("mapView", "Tilted")!!) }.getOrDefault(MapView.Tilted),
            reaction = runCatching { Reaction.valueOf(prefs.getString("reaction", "Usual")!!) }.getOrDefault(Reaction.Usual), knownRoads = prefs.getBoolean("knownRoads", false),
            fasterFromMin = prefs.getInt("fasterFromMin", 3), wifiOnly = prefs.getBoolean("wifiOnly", false), favourites = places("favourites"),
            brief = prefs.getBoolean("brief", false), kilometres = prefs.getBoolean("kilometres", false), calmMap = prefs.getBoolean("calmMap", false),
            offlineOnly = prefs.getBoolean("offlineOnly", false), onlineTraffic = prefs.getBoolean("onlineTraffic", true),
            onlineSearch = prefs.getBoolean("onlineSearch", true), onlineChargers = prefs.getBoolean("onlineChargers", true),
            rememberCar = prefs.getBoolean("rememberCar", true), parkOnDisconnect = prefs.getBoolean("parkOnDisconnect", false), askWhenConnected = prefs.getStringSet("askWhenConnected", null).orEmpty().toSet(),
            goal = prefs.getString("goal", null)?.let { runCatching { RouteGoal.valueOf(it) }.getOrNull() } ?: if (prefs.getBoolean("preferShortest", false)) RouteGoal.Shortest else RouteGoal.Quickest,
            breakReminder = prefs.getBoolean("breakReminder", true),
            stoppedAt = runCatching { JSONArray(prefs.getString("stoppedAt", null) ?: "[]") }.getOrNull()?.let { a -> (0 until a.length()).mapNotNull { i -> runCatching { StoppedAt.fromJson(a.getJSONObject(i)) }.getOrNull() } }.orEmpty(),
            ev = prefs.getString("ev", null)?.let { runCatching { EvRange.fromJson(JSONObject(it)) }.getOrNull() } ?: EvRange(),
            carsLeft = pins(),
            avoidMotorways = prefs.getBoolean("avoidMotorways", false),
            avoidTolls = prefs.getBoolean("avoidTolls", false),
            avoidFerries = prefs.getBoolean("avoidFerries", false),
            avoidUnpaved = prefs.getBoolean("avoidUnpaved", false), avoidHard = prefs.getBoolean("avoidHard", false),
            sectionFrom = place("sectionFrom"), sectionTo = place("sectionTo"),
            home = place("home"), work = place("work"), recents = recents,
            driveRatios = prefs.getString("driveRatios", "")!!.split(',').mapNotNull { it.toDoubleOrNull() },
            cars = cars(), pausePodcasts = prefs.getBoolean("pausePodcasts", true), musicStrip = prefs.getBoolean("musicStrip", false), quietDrive = prefs.getBoolean("quietDrive", false),
            blackNight = prefs.getBoolean("blackNight", false), sunTheme = prefs.getBoolean("sunTheme", true), sayBends = prefs.getBoolean("sayBends", true), turnSound = prefs.getBoolean("turnSound", true), cameraWarnings = prefs.getBoolean("cameraWarnings", true), hudMirrored = prefs.getBoolean("hudMirrored", false),
            weather = prefs.getBoolean("weather", false),
            londonNews = prefs.getBoolean("londonNews", false), reportsServer = prefs.getString("reportsServer", "").orEmpty(), shareReports = prefs.getBoolean("shareReports", false),
            vehicle = prefs.getString("vehicle", null)?.let { runCatching { Vehicle.fromJson(JSONObject(it)) }.getOrNull() } ?: Vehicle(),
            parked = prefs.getString("parked", null)?.let { runCatching { SavedPlace.fromJson(JSONObject(it)) }.getOrNull() }, parkedMs = prefs.getLong("parkedMs", 0),
            walkTo = prefs.getString("walkTo", null)?.let { runCatching { SavedPlace.fromJson(JSONObject(it)) }.getOrNull() },
            dashcam = prefs.getBoolean("dashcam", false), dashcamGb = prefs.getInt("dashcamGb", 2), dashcamSound = prefs.getBoolean("dashcamSound", false),
            inCalls = runCatching { InCalls.valueOf(prefs.getString("inCalls", "Silent")!!) }.getOrDefault(InCalls.Silent),
            tomtomKey = SecretBox.open(prefs.getString("tomtomKey", "")!!), hereKey = SecretBox.open(prefs.getString("hereKey", "")!!),
            highwaysKey = SecretBox.open(prefs.getString("highwaysKey", "")!!),
        )
    }

    private fun pins(): Map<String, CarPin> {
        val o = runCatching { JSONObject(prefs.getString("carsLeft", null) ?: "{}") }.getOrNull() ?: return emptyMap()
        return o.keys().asSequence().mapNotNull { k ->
            runCatching { o.getJSONObject(k).let { k to CarPin(k, SavedPlace.fromJson(it.getJSONObject("place")), it.getLong("at"), it.optDouble("acc", 0.0)) } }.getOrNull()
        }.toMap()
    }

    private fun cars(): Map<String, CarSound> {
        val o = runCatching { JSONObject(prefs.getString("cars", null) ?: "{}") }.getOrNull() ?: return emptyMap()
        return o.keys().asSequence().mapNotNull { k ->
            runCatching { o.getJSONObject(k).let { k to CarSound(Output.valueOf(it.getString("output")), if (it.has("lead")) it.getInt("lead") else null, it.optBoolean("right"),
                runCatching { com.drivemate.app.voice.Fallback.valueOf(it.getString("fallback")) }.getOrDefault(com.drivemate.app.voice.Fallback.Automatic)) } }.getOrNull()
        }.toMap()
    }

    /** Every setting but the keys, and but the address that reports go to: each with its kind, as Android keeps them. */
    fun backup(): JSONObject {
        update { it } // all of them written, those never touched as well
        val o = JSONObject()
        for ((k, v) in prefs.all) if (k !in NOT_IN_BACKUP) when (v) {
            is Boolean, is Int, is Long, is String -> o.put(k, v)
            is Float -> o.put(k, v.toDouble())
            is Set<*> -> o.put(k, JSONArray(v.toList()))
        }
        return o
    }

    /** False: it could not be read, and everything is as it was. A name or a kind of value that this app does not know is left out. */
    fun restore(o: JSONObject): Boolean {
        val was = _values.value
        update { it }
        val e = prefs.edit()
        for ((k, now) in prefs.all) {
            if (k in NOT_IN_BACKUP || !o.has(k)) continue
            runCatching {
                when (now) {
                    is Boolean -> e.putBoolean(k, o.getBoolean(k))
                    is Int -> e.putInt(k, o.getInt(k))
                    is Long -> e.putLong(k, o.getLong(k))
                    is Float -> e.putFloat(k, o.getDouble(k).toFloat())
                    is String -> e.putString(k, o.getString(k))
                    is Set<*> -> e.putStringSet(k, o.getJSONArray(k).let { a -> (0 until a.length()).map { a.getString(it) }.toSet() })
                    else -> {}
                }
            }
        }
        // Not written while there is none, so its kind is not to be seen above.
        for (k in PLACES) if (o.has(k)) runCatching { e.putString(k, SavedPlace.fromJson(JSONObject(o.getString(k))).toJson().toString()) }
        e.commit()
        val new = runCatching { load() }.getOrNull()
        update { new ?: was }
        return new != null
    }

    fun update(change: (Values) -> Values) {
        val was = _values.value
        val v = change(was)
        _values.value = v
        // A key that cannot be sealed this time keeps what is stored, if it is the same key and sealed.
        fun sealed(name: String, now: String, before: String) = SecretBox.seal(now).ifEmpty {
            prefs.getString(name, "")!!.takeIf { now.isNotEmpty() && now == before && it.startsWith(SecretBox.PREFIX) }.orEmpty()
        }
        prefs.edit()
            .putString("theme", v.theme.name)
            .putBoolean("voice", v.voice)
            .putBoolean("recordDrives", v.recordDrives)
            .putBoolean("alertsOnly", v.alertsOnly).putInt("voiceVolume", v.voiceVolume).putString("speedWarning", v.speedWarning.name)
            .putString("carIcon", v.carIcon.name).putBoolean("layerTraffic", v.layers.traffic).putBoolean("layerBuildings", v.layers.buildings)
            .putBoolean("layerHills", v.layers.hills).putBoolean("layerCameras", v.layers.cameras).putBoolean("layerSatellite", v.layers.satellite).putBoolean("layerDiffers", v.layers.differs).putBoolean("layerImmersive", v.layers.immersive)
            .putBoolean("layerStreets", v.layers.streets).putBoolean("layerPlaces", v.layers.places).putBoolean("layerLimits", v.layers.limits)
            .putBoolean("landmarks", v.landmarks).putBoolean("nearTurn", v.nearTurn).putBoolean("fuelPrices", v.fuelPrices).putBoolean("payReminders", v.payReminders)
            .putBoolean("drivingRecord", v.drivingRecord).putBoolean("sunWarnings", v.sunWarnings).putBoolean("dashcamKnock", v.dashcamKnock)
            .putString("screenStyle", v.screenStyle.name).putBoolean("keepTrips", v.keepTrips).putString("rerouting", v.rerouting.name).putStringSet("quietAlerts", v.quiet.map { it.name }.toSet()).putString("speaker", v.speaker)
            .putBoolean("showSpeed", v.showSpeed).putBoolean("showLimit", v.showLimit).putString("mapView", v.mapView.name)
            .putString("reaction", v.reaction.name).putBoolean("knownRoads", v.knownRoads)
            .putInt("fasterFromMin", v.fasterFromMin).putBoolean("wifiOnly", v.wifiOnly).putString("favourites", JSONArray(v.favourites.map { it.toJson() }).toString())
            .putBoolean("brief", v.brief).putBoolean("kilometres", v.kilometres).putBoolean("calmMap", v.calmMap)
            .putBoolean("offlineOnly", v.offlineOnly).putBoolean("onlineTraffic", v.onlineTraffic).putBoolean("onlineSearch", v.onlineSearch).putBoolean("onlineChargers", v.onlineChargers)
            .putBoolean("rememberCar", v.rememberCar).putBoolean("parkOnDisconnect", v.parkOnDisconnect).putStringSet("askWhenConnected", v.askWhenConnected).putString("goal", v.goal.name).putBoolean("breakReminder", v.breakReminder)
            .putString("stoppedAt", JSONArray(v.stoppedAt.map { it.toJson() }).toString())
            .putString("ev", v.ev.toJson().toString())
            .putString("carsLeft", JSONObject().also { o -> v.carsLeft.forEach { (k, p) -> o.put(k, p.toJson()) } }.toString())
            .putBoolean("setupDone", v.setupDone)
            .putString("addresses", JSONArray(v.addresses.map { it.toJson() }).toString())
            .putBoolean("avoidMotorways", v.avoidMotorways)
            .putBoolean("avoidTolls", v.avoidTolls)
            .putBoolean("avoidFerries", v.avoidFerries)
            .putBoolean("avoidUnpaved", v.avoidUnpaved).putBoolean("avoidHard", v.avoidHard)
            .putString("sectionFrom", v.sectionFrom?.toJson()?.toString())
            .putString("sectionTo", v.sectionTo?.toJson()?.toString())
            .putString("home", v.home?.toJson()?.toString())
            .putString("work", v.work?.toJson()?.toString())
            .putString("driveRatios", v.driveRatios.joinToString(","))
            .putString("recents", JSONArray(v.recents.map { it.toJson() }).toString())
            .putString("cars", JSONObject().also { o -> v.cars.forEach { (k, s) -> o.put(k, JSONObject().put("output", s.output.name).put("right", s.phoneOnRight).put("fallback", s.fallback.name).also { j -> s.leadMs?.let { j.put("lead", it) } }) } }.toString())
            .putBoolean("pausePodcasts", v.pausePodcasts).putString("inCalls", v.inCalls.name).putBoolean("musicStrip", v.musicStrip).putBoolean("quietDrive", v.quietDrive)
            .putBoolean("blackNight", v.blackNight).putBoolean("sunTheme", v.sunTheme).putBoolean("sayBends", v.sayBends).putBoolean("turnSound", v.turnSound).putBoolean("cameraWarnings", v.cameraWarnings).putBoolean("hudMirrored", v.hudMirrored)
            .putBoolean("weather", v.weather)
            .putBoolean("londonNews", v.londonNews).putString("reportsServer", v.reportsServer).putBoolean("shareReports", v.shareReports)
            .putString("vehicle", v.vehicle.toJson().toString())
            .putString("parked", v.parked?.toJson()?.toString()).putLong("parkedMs", v.parkedMs)
            .putString("walkTo", v.walkTo?.toJson()?.toString())
            .putBoolean("dashcam", v.dashcam).putInt("dashcamGb", v.dashcamGb).putBoolean("dashcamSound", v.dashcamSound)
            .putString("tomtomKey", sealed("tomtomKey", v.tomtomKey, was.tomtomKey))
            .putString("hereKey", sealed("hereKey", v.hereKey, was.hereKey))
            .putString("highwaysKey", sealed("highwaysKey", v.highwaysKey, was.highwaysKey))
            .apply()
    }

    /** The car was left at [lat], [lon] for [place]. */
    fun stoppedAt(place: SavedPlace, lat: Double, lon: Double) = update { v -> v.copy(stoppedAt = (listOf(StoppedAt(place, lat, lon)) + v.stoppedAt.filterNot { it.place.samePlace(place) }).take(60)) }

    /** Keeps [p] as a favourite, or lets it go. */
    fun favourite(p: SavedPlace, keep: Boolean) = update { v -> v.copy(favourites = (if (keep) listOf(p) else emptyList()) + v.favourites.filterNot(p::samePlace)) }

    /** Puts [p] first in the recent destinations (at most 12, no repeats). */
    fun addRecent(p: SavedPlace) = update { v ->
        v.copy(recents = (listOf(p) + v.recents.filterNot(p::samePlace)).take(12))
    }

    private companion object {
        val PLACES = setOf("home", "work", "sectionFrom", "sectionTo")
        /** The keys, sealed to this phone; the server for reports, which a file from somebody else must not change; and where the car is now. */
        val NOT_IN_BACKUP = setOf("tomtomKey", "hereKey", "highwaysKey", "reportsServer", "shareReports", "parked", "parkedMs", "walkTo", "carsLeft", "setupDone")
    }
}
