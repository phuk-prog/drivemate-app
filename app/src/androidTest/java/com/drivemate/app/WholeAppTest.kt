package com.drivemate.app

import android.content.pm.ActivityInfo
import android.graphics.Bitmap
import android.graphics.PixelFormat
import android.graphics.Rect
import android.media.ImageReader
import androidx.car.app.OnDoneCallback
import androidx.car.app.SurfaceContainer
import androidx.car.app.model.Distance
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.SearchTemplate
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.navigation.model.RoutePreviewNavigationTemplate
import androidx.car.app.navigation.model.RoutingInfo
import androidx.car.app.testing.SessionController
import androidx.car.app.testing.TestCarContext
import androidx.car.app.testing.TestScreenManager
import androidx.car.app.testing.navigation.TestNavigationManager
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipe
import androidx.lifecycle.Lifecycle
import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.car.CarMap
import com.drivemate.app.car.CarPlacesScreen
import com.drivemate.app.car.CarPreviewScreen
import com.drivemate.app.car.CarSearchScreen
import com.drivemate.app.car.CarSession
import com.drivemate.app.car.NavScreen
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.location.GpsSource
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.arrivalText
import com.drivemate.app.ui.theme.ThemeChoice
import com.drivemate.app.ui.turnDistanceText
import java.io.File
import java.time.format.DateTimeFormatter
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.ExternalResource

/**
 * The real app on the emulator, on real Oldham roads: from Home to arrival with every interruption on the way, and the
 * car's screen beside the phone's on the same drive. Positions are given to the app where its GPS would put them.
 */
class WholeAppTest {
    private val tools = InstrumentationRegistry.getInstrumentation()
    private val app get() = tools.targetContext.applicationContext as DriveMateApp

    @get:Rule(order = 0) val allowed = object : ExternalResource() {
        override fun before() {
            for (p in listOf("ACCESS_FINE_LOCATION", "ACCESS_COARSE_LOCATION", "POST_NOTIFICATIONS"))
                tools.uiAutomation.grantRuntimePermission(app.packageName, "android.permission.$p")
        }
    }
    // v2: work that ends in the background comes back through the test's clock, as it comes back to the main thread in the real app. The
    // older rule went on where it ended, and now and then laid out the screen on a background thread.
    @get:Rule(order = 1) val rule = createAndroidComposeRule<MainActivity>()

    private fun <T> main(what: () -> T): T {
        var r: Result<T>? = null
        tools.runOnMainSync { r = runCatching(what) }
        return r!!.getOrThrow()
    }

    /** One line of the score, kept in a file the start check prints. A [known] fault must still be there. */
    private fun score(what: String, known: String? = null, check: () -> Unit) {
        val error = runCatching(check).exceptionOrNull()
        File(app.filesDir, "score.tsv").appendText("SCORE\t${if (error == null) "pass" else "FAULT"}\t$what\t${error?.toString().orEmpty().replace('\n', ' ').take(500)}\n")
        if (LOOKING) return
        if (known == null) error?.let { throw AssertionError("$what: $it", it) } else assertTrue("$what works now: take its known fault away ($known)", error != null)
    }
    private fun note(line: String) = File(app.filesDir, "score.tsv").appendText("$line\n")

    private fun keep(name: String, b: Bitmap, side: Int = 520) {
        val f = side.toFloat() / b.width
        val small = Bitmap.createScaledBitmap(b.copy(Bitmap.Config.ARGB_8888, false), side, (b.height * f).toInt(), true)
        File(app.filesDir, "shots").mkdirs()
        File(app.filesDir, "shots/$name.jpg").outputStream().use { small.compress(Bitmap.CompressFormat.JPEG, 60, it) }
    }
    private fun screenshot(name: String) = runCatching { Thread.sleep(1500); keep(name, tools.uiAutomation.takeScreenshot()!!) }

    private val home = SavedPlace("Work Yard", "Oldham", 53.526, -2.088)

    @Before fun oldham() {
        val asset = { name: String, to: File -> to.parentFile!!.mkdirs(); tools.context.assets.open(name).use { i -> to.outputStream().use { i.copyTo(it) } } }
        val e = CoreDownloader.Edition("map-2026-12-14", "", emptyList(), "x")
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) asset(n, File(app.routing.core.folderFor(e), n))
        asset("north-west-england.pmtiles", File(app.filesDir, "maps/north-west-england.pmtiles"))
        main { app.routing.core.use(e); app.routing.reopen(); app.reloadMaps() }
        // Search is somebody else's test: only that the file is there, so Home opens up.
        val s = app.routing.searchData
        s.file.parentFile!!.mkdirs()
        s.file.writeText("x")
        File(s.file.parentFile, "installed.txt").writeText(com.drivemate.app.search.SearchData.RAW_SHA256)
        runBlocking { s.download() }
        main { app.settings.update { Settings.Values(setupDone = true, home = home, theme = ThemeChoice.Day) } }
        quiet()
        t = 1000.0
        place(53.517, -2.105, 0.0)
    }

    @After fun tidy() {
        main {
            app.routing.endDrive()
            app.routing.closePreview()
            app.settings.update { Settings.Values() }
            app.routing.deleteOffline()
            app.gps.stop()
        }
        File(app.filesDir, "maps").listFiles()?.forEach { it.delete() }
    }

    // --- A pretend GPS.

    private val gps = GpsFilter()
    private var t = 1000.0
    /** The emulator's own GPS must not join in. */
    private fun quiet() { rule.waitForIdle(); main { app.gps.stop() } }
    @Suppress("UNCHECKED_CAST")
    private val state get() = GpsSource::class.java.getDeclaredField("_state").apply { isAccessible = true }.get(app.gps) as MutableStateFlow<GpsSource.State>
    private fun give(e: GpsFilter.Estimate) {
        // The map moves by the phone's clock.
        val now = android.os.SystemClock.elapsedRealtimeNanos() / 1e9
        main { state.value = GpsSource.State(running = true, estimate = e.copy(tSeconds = now), satellitesUsed = 9, satellitesSeen = 12) }
        tools.waitForIdleSync()
    }
    private fun place(lat: Double, lon: Double, heading: Double, speed: Double = 0.0) { t += 1; give(gps.update(t, lat, lon, 5.0, speed, if (speed > 0) heading else Double.NaN)) }

    /** The route [pts] as a place for each second, at 8 m a second. */
    private fun seconds(pts: DoubleArray): List<DoubleArray> {
        val out = mutableListOf<DoubleArray>()
        for (i in 1 until pts.size / 2) {
            val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
            val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
            val len = Math.hypot(dx, dy)
            var at = 0.0
            while (at < len) {
                val f = at / len
                out += doubleArrayOf(pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * f, pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * f, (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360)
                at += 8.0
            }
        }
        return out
    }
    private fun drive(list: List<DoubleArray>, each: () -> Unit = {}) = list.forEach { place(it[0], it[1], it[2], 8.0); each() }
    private fun wait(what: String, seconds: Int = 20, ready: () -> Boolean) {
        val until = System.currentTimeMillis() + seconds * 1000
        while (!ready()) { if (System.currentTimeMillis() > until) throw AssertionError("waited $seconds s for $what"); Thread.sleep(50); rule.mainClock.advanceTimeBy(50) }
        rule.waitForIdle()
    }
    private fun shows(text: String) = rule.onAllNodesWithText(text).fetchSemanticsNodes().isNotEmpty()
    private fun has(d: String) = rule.onAllNodesWithContentDescription(d).fetchSemanticsNodes().isNotEmpty()
    private fun tap(d: String) { rule.onNodeWithContentDescription(d).performClick(); rule.waitForIdle() }
    private val ui get() = app.routing.drive.value!!.ui.value

    @Test fun from_home_to_arrival_with_every_interruption() {
        wait("Home") { has("Drive to Home") }
        score("App: Home: moved with a finger, and back to where I am") {
            rule.onNodeWithContentDescription("Back to where I am").assertDoesNotExist()
            rule.onRoot().performTouchInput { swipe(Offset(width * 0.5f, height * 0.3f), Offset(width * 0.7f, height * 0.4f), 300) }
            wait("the way back") { has("Back to where I am") }; tap("Back to where I am"); wait("back") { !has("Back to where I am") }
        }
        score("App: Home: zoom from TalkBack's menu of the map") {
            val does = rule.onNodeWithContentDescription("Map").fetchSemanticsNode().config[androidx.compose.ui.semantics.SemanticsActions.CustomActions]
            for (a in listOf("Zoom in", "Zoom out")) assertTrue(a, main { does.first { it.label == a }.action() })
            rule.waitForIdle()
        }
        score("App: Home, then the routes, then Back") {
            tap("Drive to Home"); wait("Go") { shows("GO") }
            rule.onNodeWithText("Work Yard").assertIsDisplayed()
            screenshot("preview")
            tap("Back"); wait("Home again") { has("Drive to Home") }
            assertNull(app.routing.preview.value)
        }
        score("App: Go starts the drive") { tap("Drive to Home"); wait("Go") { shows("GO") }; rule.onNodeWithText("GO").performClick(); wait("the drive") { has("End drive") } }
        val all = seconds(app.routing.drive.value!!.routePoints())
        assertTrue("a drive worth the name: ${all.size} s", all.size > 60)
        drive(all.take(20))
        score("App: Mute is kept as a setting, and Unmute") {
            tap("Mute"); assertTrue(!app.settings.values.value.voice && app.voice.muted); tap("Unmute"); assertTrue(app.settings.values.value.voice && !app.voice.muted)
        }
        screenshot("drive-day")
        // Standing: a moving car is drawn a second or so ahead of its last position.
        all[19].let { p -> repeat(6) { place(p[0], p[1], p[2]) } }
        val size = rule.onRoot().fetchSemanticsNode().size
        val x = size.width / 2f
        val y = size.height * 0.72f
        /** How far the middle of the map is from the car, in metres. */
        fun away(): Double { val p = app.phoneMap.pointAt(x, y)!!; val s = ui.state!!; return Engine.distanceM(p[0], p[1], s.snappedLat, s.snappedLon) }
        fun drag() { rule.onRoot().performTouchInput { swipe(Offset(x, size.height * 0.55f), Offset(x + 200, size.height * 0.62f), 300) }; Thread.sleep(300) }
        score("App: Map: under the car to begin with") { Thread.sleep(500); assertTrue("${away()} m", away() < 25) }
        score("App: Map: moved with a finger, back at one tap of the compass") { drag(); val moved = away(); assertTrue("it moved: $moved m", moved > 25); tap("Compass"); Thread.sleep(500); assertTrue("back: ${away()} m", away() < 25) }
        score("App: Map: moved, and back by itself after 8 s") { drag(); assertTrue(away() > 25); rule.mainClock.advanceTimeBy(8500); rule.waitForIdle(); Thread.sleep(500); assertTrue("back: ${away()} m", away() < 25) }
        score("App: Overview, and back") { tap("Overview"); screenshot("overview"); tap("Recentre"); Thread.sleep(500); assertTrue("back: ${away()} m", away() < 25) }

        val third = all.size / 3
        score("App: screen off or another app in front: the drive goes on") {
            val was = ui.state!!.alongM
            rule.activityRule.scenario.moveToState(Lifecycle.State.CREATED)
            drive(all.subList(20, third))
            assertTrue("went on: $was to ${ui.state!!.alongM}", ui.state!!.alongM > was + 20)
            rule.activityRule.scenario.moveToState(Lifecycle.State.RESUMED); quiet(); place(all[third][0], all[third][1], all[third][2], 8.0)
            wait("the drive again") { has("End drive") }
        }
        score("App: turned sideways and back, the drive goes on") {
            rule.activityRule.scenario.onActivity { it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE }
            wait("sideways") { rule.onRoot().fetchSemanticsNode().size.let { it.width > it.height } }
            drive(all.subList(third, third + 4)); rule.onNodeWithContentDescription("End drive").assertIsDisplayed(); rule.onNodeWithContentDescription("Compass").assertIsDisplayed()
            main { app.settings.update { it.copy(theme = ThemeChoice.Night) } }
            screenshot("sideways-night")
            rule.activityRule.scenario.onActivity { it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_PORTRAIT }
            wait("upright") { rule.onRoot().fetchSemanticsNode().size.let { it.width < it.height } }
        }
        screenshot("drive-night")
        score("App: closed by the phone and opened again, the drive goes on") {
            rule.activityRule.scenario.recreate(); quiet(); place(all[third + 4][0], all[third + 4][1], all[third + 4][2], 8.0)
            wait("the drive again") { has("End drive") }
        }
        score("App: an update of the maps waits for the drive") { main { app.updates.check() }; Thread.sleep(500); assertEquals("", app.updates.ui.value.doing) }
        score("App: End drive, Keep driving") {
            tap("End drive"); rule.onNodeWithText("Keep driving").performClick(); rule.waitForIdle(); assertNotNull(app.routing.drive.value)
        }
        val last = all.subList(third + 5, all.size)
        score("App: arrives, and says so") {
            drive(last); repeat(15) { place(all.last()[0], all.last()[1], all.last()[2]) }
            wait("arrival") { shows("You have arrived") }
            assertTrue(!ui.routeChanged)
        }
        screenshot("arrived")
        score("App: Parking near here, after arriving") { rule.onNodeWithText("Parking near here").performClick(); wait("parking") { shows("Parking") && app.routing.drive.value == null }; tap("Back"); wait("Home") { has("Drive to Home") } }
        score("App: the place is in the recent ones") { assertEquals(home, app.settings.values.value.recents.first()) }
    }

    @Test fun buttons_when_there_is_no_position() {
        wait("Home") { has("Drive to Home") }
        main { app.gps.stop() }
        rule.waitForIdle()
        score("App: Fuel with no position yet says why nothing happens") {
            rule.onNodeWithText("Fuel").performClick(); rule.waitForIdle()
            wait("why") { shows("Finding your position. Go near a window, or turn on Wi-Fi.") }
            tap("Back"); wait("Home again") { has("Drive to Home") }
        }
        score("App: Drive to Home with no position yet says why") { tap("Drive to Home"); wait("why") { shows("Finding your position. Go near a window, or turn on Wi-Fi.") } }
    }

    // --- The car's screen.

    private fun startDrive() {
        main { app.routing.showPreview(home, 53.517, -2.105, null, 0) }
        wait("a route") { app.routing.preview.value?.plan != null }
        main { assertNull(app.routing.startDrive(app.voice, 0) { p, m, l -> app.feed.setRoute(p, m, l) }); app.feed.follow() }
        rule.waitForIdle()
    }

    private fun text(d: Distance) = when (d.displayUnit) {
        Distance.UNIT_YARDS -> "%.0f yds".format(d.displayDistance)
        Distance.UNIT_MILES_P1 -> "%.1f mi".format(d.displayDistance)
        else -> "%.0f mi".format(d.displayDistance)
    }

    @Test fun the_car_shows_what_the_phone_shows() {
        startDrive()
        val car = main { TestCarContext.createCarContext(app) }
        val session = main { CarSession() }
        val control = main { SessionController(session, car, android.content.Intent()).moveToState(Lifecycle.State.RESUMED) }
        val screens = car.getCarService(TestScreenManager::class.java)
        val nav = main { screens.top as NavScreen }
        // The testing library moves the session, not the screen on it.
        main { androidx.car.app.testing.ScreenController(nav).moveToState(Lifecycle.State.RESUMED) }
        val map = NavScreen::class.java.getDeclaredField("map").apply { isAccessible = true }.get(nav) as CarMap
        val all = seconds(app.routing.drive.value!!.routePoints())
        val diff = sortedMapOf<String, MutableList<String>>()
        var looked = 0
        var withLanes = 0
        var withLimit = 0
        fun differ(what: String, phone: String, car: String) { diff.getOrPut(what) { mutableListOf() }; if (phone != car) diff[what]!! += "phone $phone, car $car" }
        val clock = DateTimeFormatter.ofPattern("HH:mm")
        fun compare() {
            val u: DriveController.Ui = ui
            val s = u.state!!
            if (s.arrived || s.offRoute || !s.onRoute) return
            val step = u.steps[s.stepIndex]
            val (tpl, eta) = main { nav.onGetTemplate() as NavigationTemplate to arrivalText(s.remainingS + (u.trafficDelayS ?: 0.0)) }
            val info = tpl.navigationInfo as RoutingInfo
            ++looked
            val pass = u.passes.getOrNull(s.passIndex)
            differ("instruction", pass?.label(s.roadRefStyle == com.drivemate.app.engine.Navigation.RefStyle.Motorway) ?: step.text, info.currentStep!!.cue.toString())
            differ("distance to the turn", turnDistanceText(if (pass != null) s.toPassM else s.toStepM), text(info.currentDistance!!))
            val lanes = pass?.lanesAt(s.laneStage) ?: if (s.showLanes(u.gpsLost)) step.lanesAt(s.laneStage) else null
            differ("lanes", "${lanes?.arrows?.size ?: 0}", "${info.currentStep!!.lanes.size}")
            differ("arrival time", eta, tpl.destinationTravelEstimate!!.arrivalTimeAtDestination!!.let { java.time.Instant.ofEpochMilli(it.timeSinceEpochMillis).atZone(java.time.ZoneId.systemDefault()).format(clock) })
            differ("distance left", turnDistanceText(s.remainingM), text(tpl.destinationTravelEstimate!!.remainingDistance!!))
            // What CarMap draws in its corner.
            differ("speed limit", "${if (u.gpsLost) 0 else s.speedLimitMph}", "${map.limitMph}")
            differ("speed", "${u.speedMph}", "${map.speedMph}")
            differ("red over the limit", "${u.overLimit}", "${map.overLimit}")
            if (lanes != null) ++withLanes
            if (map.limitMph > 0) ++withLimit
            differ("next step", u.steps.getOrNull(s.thenIndex).takeIf { pass == null }?.text ?: if (pass != null) step.text else "", info.nextStep?.cue?.toString() ?: "")
        }
        // Where a limit is first known: the same place at speeds about it. A place further on or back would be a new route.
        var limitsLookedAt = false
        fun red() {
            val limit = ui.state!!.speedLimitMph
            if (limitsLookedAt || limit == 0) return
            limitsLookedAt = true
            val here = state.value.estimate!!
            score("Car: red over the limit when the phone is, from 2 mph over") {
                for (over in listOf(0, 1, 2, 5)) {
                    // It has to last: one fix over the line is as likely the GPS as the car.
                    repeat(5) { give(here.copy(speedMps = (limit + over + 0.3) / 2.236936)); Thread.sleep(600) }
                    assertEquals("$limit + $over", "${limit + over} mph, red ${over > 1}", "${map.speedMph} mph, red ${map.overLimit}")
                    assertEquals(ui.overLimit, map.overLimit)
                }
            }
        }
        // Well short of the end: near it the drive is over, and there is nothing left to show.
        drive(all.take(all.size - 45)) { compare(); red() }
        score("Car: a limit was known somewhere") { assertTrue(limitsLookedAt) }
        note("CAR\t$looked looked at, $withLanes with lanes, $withLimit with a limit")
        score("Car: looked at all along the drive") { assertTrue("$looked of ${all.size}", looked > all.size / 2) }
        for ((what, d) in diff) score("Car: $what as on the phone") { assertTrue("${d.size} of $looked differ, as: ${d.distinct().take(4)}", d.isEmpty()) }

        // Seven positions, a second apart as a phone gives them, some a little early.
        score("Car: a new picture for every position") {
            val trips = car.getCarService(TestNavigationManager::class.java)
            val before = trips.tripsSent.size
            for (k in 0 until 8) { val p = all[all.size - 45 + k]; place(p[0], p[1], p[2], 8.0); Thread.sleep(if (k % 2 == 0) 960 else 1000) }
            assertTrue("${trips.tripsSent.size - before} of 8", trips.tripsSent.size - before >= 8)
        }
        score("Car: draws its map on the car's screen") {
            val reader = ImageReader.newInstance(800, 480, PixelFormat.RGBX_8888, 3) // what the renderer draws in
            main { map.onSurfaceAvailable(SurfaceContainer(reader.surface, 800, 480, 160)); map.onVisibleAreaChanged(Rect(280, 0, 800, 480)) }
            var img: android.media.Image? = null
            val until = System.currentTimeMillis() + 9000
            while (System.currentTimeMillis() < until) { Thread.sleep(100); reader.acquireLatestImage()?.let { img?.close(); img = it } }
            val i = img ?: throw AssertionError("no picture")
            val plane = i.planes[0]
            val b = Bitmap.createBitmap(plane.rowStride / plane.pixelStride, 480, Bitmap.Config.ARGB_8888).apply { copyPixelsFromBuffer(plane.buffer) }
            keep("car", b, 800)
            val colours = (0 until 800 step 7).flatMap { x -> (0 until 480 step 7).map { y -> b.getPixel(x, y) } }.toSet().size
            assertTrue("$colours colours", colours > 20)
            i.close()
            main { map.onSurfaceDestroyed(SurfaceContainer(reader.surface, 800, 480, 160)) }
        }
        score("Car: unplugged in the middle of a drive, the phone goes on") {
            main { control.moveToState(Lifecycle.State.DESTROYED) }
            val was = ui.state!!.alongM
            assertNotNull(app.routing.drive.value)
            place(all[all.size - 36][0], all[all.size - 36][1], all[all.size - 36][2], 8.0)
            assertTrue(ui.state!!.alongM >= was - 100)
        }
        score("Car: plugged in again, it shows the drive at once") {
            val car2 = main { TestCarContext.createCarContext(app) }
            main { SessionController(CarSession(), car2, android.content.Intent()).moveToState(Lifecycle.State.RESUMED) }
            val again = main { car2.getCarService(TestScreenManager::class.java).top as NavScreen }
            val tpl = main { again.onGetTemplate() as NavigationTemplate }
            assertTrue(tpl.navigationInfo is RoutingInfo)
            // End, from the car.
            val end = tpl.actionStrip!!.actions.first { it.title.toString() == "End" }
            main { end.onClickDelegate!!.sendClick(object : OnDoneCallback {}) }
            tools.waitForIdleSync()
            assertNull(app.routing.drive.value)
        }
    }

    @Test fun the_car_from_places_to_go() {
        val car = main { TestCarContext.createCarContext(app) }
        score("Car: Places") {
            val t = main { CarPlacesScreen(car).onGetTemplate() as ListTemplate }
            assertEquals(1, t.singleList!!.items.size)
        }
        score("Car: Search opens") { main { CarSearchScreen(car).onGetTemplate() as SearchTemplate } }
        score("Car: the routes, planning") {
            main { app.routing.showPreview(home, 53.517, -2.105, null, 0) }
            main { CarPreviewScreen(car).onGetTemplate() as RoutePreviewNavigationTemplate }
        }
        wait("a route") { app.routing.preview.value?.plan != null }
        score("Car: the routes, to choose from and Go") {
            val t = main { CarPreviewScreen(car).onGetTemplate() as RoutePreviewNavigationTemplate }
            assertTrue(t.itemList!!.items.isNotEmpty())
        }
        score("Car: no route says so") {
            main { app.routing.showPreview(SavedPlace("Far away", "", 57.0, -4.0), 53.517, -2.105, null, 0) }
            wait("the answer") { app.routing.preview.value?.planning == false }
            main { CarPreviewScreen(car).onGetTemplate() as androidx.car.app.model.MessageTemplate }
        }
    }

    private companion object { const val LOOKING = true }
}
