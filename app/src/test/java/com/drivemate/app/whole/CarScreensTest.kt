package com.drivemate.app.whole

import android.content.Intent
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import androidx.car.app.navigation.NavigationManager
import androidx.car.app.navigation.model.MessageInfo
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.navigation.model.RoutePreviewNavigationTemplate
import androidx.car.app.navigation.model.RoutingInfo
import androidx.car.app.testing.ScreenController
import androidx.car.app.testing.SessionController
import androidx.car.app.testing.TestCarContext
import androidx.car.app.testing.TestScreenManager
import androidx.car.app.testing.navigation.TestNavigationManager
import androidx.car.app.Screen
import androidx.car.app.ScreenManager
import androidx.lifecycle.Lifecycle
import com.drivemate.app.DriveMateApp
import com.drivemate.app.car.CarFuelScreen
import com.drivemate.app.car.CarMoreScreen
import com.drivemate.app.car.CarPlacesScreen
import com.drivemate.app.car.CarPreviewScreen
import com.drivemate.app.car.CarSearchScreen
import com.drivemate.app.car.CarSession
import com.drivemate.app.car.NavScreen
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.voice.HeardTts
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Android Auto: every screen of ours in Google's own pretend car, which refuses what a real one would, with a real drive under it. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = DriveMateApp::class, sdk = [34])
class CarScreensTest {
    private val r = RealApp()
    private val app get() = r.app
    private val car = TestCarContext.createCarContext(app).also { c ->
        // What a real car says of itself before anything else.
        androidx.car.app.CarContext::class.java.getDeclaredMethod("updateHandshakeInfo", androidx.car.app.HandshakeInfo::class.java).apply { isAccessible = true }.invoke(c, androidx.car.app.HandshakeInfo("car", 7))
    }
    private val screens get() = car.getCarService(ScreenManager::class.java) as TestScreenManager
    private val nav get() = car.getCarService(NavigationManager::class.java) as TestNavigationManager

    private fun open(): NavScreen {
        val s = SessionController(CarSession(), car, Intent())
        s.moveToState(Lifecycle.State.RESUMED)
        r.pass(200)
        return top() as NavScreen
    }

    private fun buttons(t: Template) = (t as NavigationTemplate).actionStrip!!.actions.associateBy { it.title.toString() }
    private fun rows(t: Template) = (t as ListTemplate).singleList!!.items.map { it as Row }
    private fun Row.press() = onClickDelegate!!.sendClick(object : androidx.car.app.OnDoneCallback {}).also { r.pass(100) }
    private fun androidx.car.app.model.Action.press() = onClickDelegate!!.sendClick(object : androidx.car.app.OnDoneCallback {}).also { r.pass(100) }
    /** The screen on top, as the car shows it. Its own pretend screen manager does not bring a pushed one to life. */
    private fun top(): Screen = screens.top.also { if (it.lifecycle.currentState == Lifecycle.State.INITIALIZED) shown(it) }
    private fun <T : Screen> shown(s: T): T { ScreenController(s).moveToState(Lifecycle.State.RESUMED); r.pass(100); return s }

    @Test fun with_nothing_to_drive_to() {
        val s = open()
        val b = buttons(s.onGetTemplate())
        assertEquals(setOf("Search", "Places", "Fuel", "Just drive"), b.keys)
        assertNull((s.onGetTemplate() as NavigationTemplate).navigationInfo)
        b.getValue("Search").press(); assertTrue(top() is CarSearchScreen); screens.pop()
        b.getValue("Places").press(); assertTrue(top() is CarPlacesScreen); screens.pop()
        b.getValue("Fuel").press(); assertTrue(top() is CarFuelScreen); screens.pop()
        r.at(53.512, -2.100)
        b.getValue("Just drive").press()
        assertTrue(r.until { app.free.value != null })
        buttons(s.onGetTemplate()).getValue("Stop").press()
        assertNull(app.free.value)
    }

    @Test fun a_whole_drive_on_the_car_s_screen() {
        val s = open()
        val d = r.drive()
        r.pass(1_000)
        assertEquals(1, nav.navigationStartedCount)
        assertEquals(setOf("Mute", "More", "End"), buttons(s.onGetTemplate()).keys)
        val seen = linkedSetOf<String>()
        r.along(d) {
            val t = s.onGetTemplate() as NavigationTemplate
            when (val i = t.navigationInfo) {
                is RoutingInfo -> {
                    val step = i.currentStep!!
                    seen += step.cue.toString()
                    assertNotNull("an arrow", step.maneuver!!.icon)
                    val ui = d.ui.value
                    val at = i.currentDistance!!
                    val m = at.displayDistance * if (at.displayUnit == androidx.car.app.model.Distance.UNIT_YARDS) 0.9144 else 1609.344
                    assertEquals("as far as on the phone", ui.state!!.toStepM, m, maxOf(10.0, ui.state!!.toStepM * 0.12, if (at.displayUnit == androidx.car.app.model.Distance.UNIT_YARDS) 0.0 else 85.0))
                    assertNotNull(t.destinationTravelEstimate)
                }
                is MessageInfo -> seen += i.title.toString()
                else -> throw AssertionError("nothing on the screen")
            }
            true
        }
        for (x in d.ui.value.steps.drop(1)) assertTrue("${x.text} in $seen", x.text in seen)
        assertEquals("You have arrived", seen.last())
        assertTrue("the screen behind the wheel is told: ${nav.tripsSent.size} in ${seen.size}", nav.tripsSent.size > 20)
        assertEquals("Work", nav.tripsSent.last().destinations.single().name.toString())
        buttons(s.onGetTemplate()).getValue("End").press()
        assertNull(app.routing.drive.value)
        assertEquals(1, nav.navigationEndedCount)
    }

    @Test fun mute_and_sound_on() {
        val s = open(); r.along(r.drive()) { it < 3 }
        buttons(s.onGetTemplate()).getValue("Mute").press()
        assertFalse(app.settings.values.value.voice)
        buttons(s.onGetTemplate()).getValue("Sound on").press()
        assertTrue(app.settings.values.value.voice)
    }

    @Test fun the_car_can_end_the_drive_and_ask_for_a_pretend_one() {
        open(); val d = r.drive()
        nav.navigationManagerCallback!!.onAutoDriveEnabled()
        r.pass(20_000)
        assertTrue("it drives by itself: ${d.alongM()}", d.alongM() > 60)
        nav.navigationManagerCallback!!.onStopNavigation(); r.pass(200)
        assertNull(app.routing.drive.value)
    }

    @Test fun more_on_the_way() {
        open(); r.along(r.drive()) { it < 12 }
        val s = shown(CarMoreScreen(car))
        val l = rows(s.onGetTemplate())
        assertEquals(listOf("Say again", "Road ahead is blocked", "Report something here", "Fuel on the way", "Why this way?"), l.map { it.title.toString() })
        r.pass(8_000); HeardTts.heard.clear()
        l[0].press(); r.pass(4_000)
        assertTrue("said again: ${r.heard}", r.heard.isNotEmpty())
        HeardTts.heard.clear()
        l[4].press(); r.pass(6_000)
        assertTrue("${r.heard}", r.heard.single().length > 10)
        assertEquals(listOf("550 yards", "Half a mile", "1 mile"), rows(shown(CarMoreScreen(car, CarMoreScreen.Page.Blocked)).onGetTemplate()).map { it.title.toString() })
        val report = rows(shown(CarMoreScreen(car, CarMoreScreen.Page.Report)).onGetTemplate())
        assertEquals(6, report.size)
        report[0].press()
        assertEquals("Crash", app.mistakes.all.value.last().kind)
    }

    @Test fun places_then_the_routes_then_go() {
        open()
        assertTrue(rows(shown(CarPlacesScreen(car)).onGetTemplate()).isEmpty())
        app.settings.update { it.copy(home = SavedPlace("12 High Street", "Oldham", 53.517, -2.105), recents = listOf(SavedPlace("Mum", "Lees", 53.52, -2.09))) }
        r.at(53.512, -2.100)
        val l = rows(shown(CarPlacesScreen(car)).onGetTemplate())
        assertEquals(listOf("Home", "Mum"), l.map { it.title.toString() })
        assertEquals("12 High Street", l[0].texts.single().toString())
        l[0].press()
        val p = top() as CarPreviewScreen
        assertTrue(r.until { app.routing.preview.value?.plan != null })
        val t = p.onGetTemplate() as RoutePreviewNavigationTemplate
        assertEquals("12 High Street", t.title.toString())
        assertTrue(t.itemList!!.items.isNotEmpty())
        t.navigateAction!!.press()
        assertNotNull(app.routing.drive.value)
        assertEquals("12 High Street", app.routing.drive.value!!.destinationName)
        assertTrue("back to the map", screens.top is NavScreen)
    }

    @Test fun nowhere_to_go_is_said_and_does_not_stop_the_app() {
        open(); r.at(53.512, -2.100)
        app.routing.showPreview(SavedPlace("The moon", "", 0.0, 0.0), 53.512, -2.100, null, 0)
        val s = shown(CarPreviewScreen(car))
        assertTrue(r.until { app.routing.preview.value?.planning == false })
        assertTrue(s.onGetTemplate() is androidx.car.app.model.MessageTemplate)
    }
}
