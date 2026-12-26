package com.drivemate.app.online

import androidx.car.app.model.Action
import androidx.car.app.model.ActionStrip
import androidx.car.app.navigation.model.NavigationTemplate
import com.drivemate.app.data.VehicleKind
import com.drivemate.app.ui.ScreenTestApp
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class WeatherTest {
    private val north = doubleArrayOf(53.0, -2.0, 54.0, -2.0) // 111 km, due north
    private val now = 1_798_000_000L

    /** One place's answer: the same in every hour but for what is given for [hour]. */
    private fun place(hour: Int = 1, temp: Double = 8.0, rain: Double = 0.0, snow: Double = 0.0, see: Double = 20_000.0, gust: Double = 10.0, from: Double = 0.0) = JSONObject().put("hourly", JSONObject().apply {
        fun row(usual: Double, then: Double) = JSONArray((0 until 6).map { if (it == hour) then else usual })
        put("time", JSONArray((0 until 6).map { now - now % 3600 + it * 3600 }))
        put("temperature_2m", row(8.0, temp)); put("precipitation", row(0.0, rain)); put("snowfall", row(0.0, snow))
        put("visibility", row(20_000.0, see)); put("wind_gusts_10m", row(10.0, gust)); put("wind_direction_10m", row(0.0, from))
    })

    private fun stops() = Weather.stops(north, 0.0, 7200.0, now - now % 3600)

    @Test fun where_and_when_to_look() {
        val s = stops()
        assertEquals("every 25 km or less", 6, s.size)
        assertEquals(0.0, s.first().alongM, 0.1)
        assertEquals(54.0, s.last().lat, 1e-6)
        assertEquals(7200, s.last().atS - s.first().atS)
        assertEquals("due north", 0.0, s[2].headingDeg, 0.1)
        assertEquals("from here on only", 53.5, Weather.stops(north, 55_600.0, 3600.0, now).first().lat, 0.01)
        assertEquals("no more than twelve", 12, Weather.stops(doubleArrayOf(50.0, -5.0, 58.0, -4.0), 0.0, 50_000.0, now).size)
        assertTrue(Weather.stops(north, 111_000.0, 10.0, now).isEmpty())
    }

    @Test fun no_street_is_given_away() {
        val a = Weather.address(listOf(Weather.Stop(53.48123, -2.24256, 0.0, now, 0.0)))
        assertTrue(a, "latitude=53.48&longitude=-2.25&" in a || "latitude=53.47&longitude=-2.25&" in a)
    }

    @Test fun the_hour_the_car_gets_there() {
        // Ice at the last place, but only in the hour before the car is there; and gales there when it is.
        val all = JSONArray(List(5) { place() } + place(hour = 2, gust = 61.0))
        val w = Weather.read(all.toString(), stops(), VehicleKind.Car)
        assertEquals(listOf(Weather.Kind.Wind), w.map { it.kind })
        assertEquals(61, w[0].worst)
        assertTrue(w[0].copy(near = "Shap").text, w[0].copy(near = "Shap").text.startsWith("Strong wind, gusts of 61 mph near Shap about "))
        assertTrue("an hour too early for it", Weather.read(JSONArray(List(5) { place() } + place(hour = 4, gust = 61.0)).toString(), stops(), VehicleKind.Car).isEmpty())
    }

    @Test fun wind_by_vehicle() {
        fun at(kind: VehicleKind, gust: Double, from: Double) = Weather.read(JSONArray(List(6) { place(hour = 0, gust = gust, from = from) }).toString(), stops(), kind).size
        assertEquals(0, at(VehicleKind.Car, 40.0, 90.0))
        assertEquals("from the side", 1, at(VehicleKind.Caravan, 40.0, 90.0))
        assertEquals("from ahead", 0, at(VehicleKind.Caravan, 40.0, 0.0))
        assertEquals(1, at(VehicleKind.Lorry, 47.0, 270.0))
        assertEquals(1, at(VehicleKind.Motorbike, 41.0, 0.0))
    }

    @Test fun ice_snow_rain_fog() {
        fun kinds(p: JSONObject) = Weather.read(JSONArray(List(6) { p }).toString(), stops(), VehicleKind.Car).map { it.kind }
        assertEquals(listOf(Weather.Kind.Ice), kinds(place(hour = 0, temp = 0.5, rain = 0.3)))
        assertEquals("cold and dry is not ice yet", emptyList<Weather.Kind>(), kinds(place(hour = 0, temp = 0.5)))
        assertEquals(listOf(Weather.Kind.Snow), kinds(place(hour = 0, temp = 0.0, rain = 1.0, snow = 0.7)))
        assertEquals(listOf(Weather.Kind.Rain), kinds(place(hour = 0, rain = 7.0)))
        assertEquals(listOf(Weather.Kind.Fog), kinds(place(hour = 0, see = 100.0)))
    }

    @Test fun no_answer_is_not_good_weather() {
        assertNull(Weather.ask(stops(), VehicleKind.Car) { throw java.io.IOException("no signal") })
        assertNull(Weather.ask(stops(), VehicleKind.Car) { "<html>" })
    }

    @Test fun the_screen_behind_the_wheel_is_allowed() {
        NavigationTemplate.Builder().setActionStrip(ActionStrip.Builder().addAction(Action.APP_ICON).build()).build()
    }
}
