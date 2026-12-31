package com.drivemate.app.data

import android.app.ActivityManager
import android.content.Context
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.LeaveWidget
import com.drivemate.app.Shortcuts
import com.drivemate.app.location.GpxRoute
import com.drivemate.app.online.FuelPrices
import com.drivemate.app.online.SharedReports
import com.drivemate.app.routing.SharedHazards
import com.drivemate.app.ui.ScreenTestApp
import java.io.File
import java.time.LocalDate
import java.time.ZoneId
import java.time.ZonedDateTime
import java.util.zip.GZIPOutputStream
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** What the app works out and keeps by itself, each against an answer known from elsewhere. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class FactsAndFilesTest {
    private val c: Context get() = ApplicationProvider.getApplicationContext()
    private val dir get() = File(c.filesDir, "facts").apply { mkdirs() }
    private fun utc(y: Int, m: Int, d: Int, h: Int, min: Int = 0) = ZonedDateTime.of(y, m, d, h, min, 0, 0, ZoneId.of("UTC")).toInstant().toEpochMilli()

    // ---- the low sun

    @Test fun the_sun_is_where_the_almanac_has_it() {
        // Greenwich at noon: 90 - 51.48 +- 23.44 at midsummer and midwinter, due south; at the equinox it rises in the east.
        SunGlare.sun(51.48, 0.0, utc(2026, 6, 21, 12)).let { assertEquals(61.95, it.highDeg, 0.3); assertEquals(180.0, it.azimuthDeg, 2.0) }
        SunGlare.sun(51.48, 0.0, utc(2026, 12, 21, 12)).let { assertEquals(15.1, it.highDeg, 0.3); assertEquals(180.0, it.azimuthDeg, 2.0) }
        SunGlare.sun(51.48, 0.0, utc(2026, 3, 20, 6, 20)).let { assertEquals(1.0, it.highDeg, 2.0); assertEquals(91.0, it.azimuthDeg, 3.0) }
    }

    @Test fun a_low_sun_matters_only_ahead_low_and_for_long_enough() {
        fun road(dLat: Double, dLon: Double, n: Int = 40) = DoubleArray(2 * n) { if (it % 2 == 0) 53.0 + dLat * (it / 2) else -2.0 + dLon * (it / 2) }
        val evening = utc(2026, 3, 20, 17, 30) // sun low in the west
        assertTrue(SunGlare.ahead(road(0.0, -0.002), 0.0, evening) > 1_500)
        assertEquals("the sun is behind", 0.0, SunGlare.ahead(road(0.0, 0.002), 0.0, evening), 0.0)
        assertEquals("at noon it is too high", 0.0, SunGlare.ahead(road(-0.001, 0.0), 0.0, utc(2026, 6, 21, 12)), 0.0)
        assertEquals("at night there is none", 0.0, SunGlare.ahead(road(0.0, -0.002), 0.0, utc(2026, 3, 20, 23)), 0.0)
        assertEquals("a short street", 0.0, SunGlare.ahead(road(0.0, -0.002, 6), 0.0, evening), 0.0)
    }

    // ---- roads I know

    @Test fun a_turn_is_known_after_three_different_days() {
        val f = File(dir, "turns.txt"); val k = KnownTurns(f)
        k.made(7.0, 100); k.made(7.0, 100); k.made(7.0, 101); k.made(0.0, 100)
        assertEquals("the same day counts once", emptySet<Double>(), k.known())
        k.made(7.0, 105); k.made(8.0, 105); k.save()
        assertEquals(setOf(7.0), KnownTurns(f).known())
        assertTrue("numbers and days, nothing else", f.readText().matches(Regex("[0-9 \\n]+")))
        KnownTurns(f).forget(); assertTrue(!f.exists())
    }

    // ---- electric range

    @Test fun range_leans_to_the_safe_side() {
        val e = EvRange(fullMiles = 200, chargePct = 80, reservePct = 15)
        assertEquals(200 * 0.65 * 0.88, e.usableM() / 1609.344, 0.01)
        assertEquals(80 - 57, e.leftPct(100 * 1609.344)) // 100 miles of 176
        assertTrue(e.leftPct(200 * 1609.344) < 0)
        assertEquals(e, EvRange.fromJson(e.toJson()))
        assertEquals("nonsense is put right", 600, EvRange.fromJson(JSONObject("""{"full":9999}""")).fullMiles)
        assertEquals(true, EvRange.Plug.Ccs.fits(listOf("CCS2 combo"))); assertEquals(false, EvRange.Plug.Chademo.fits(listOf("Type 2"))); assertNull(EvRange.Plug.Type2.fits(emptyList()))
    }

    // ---- fuel

    private fun prices(madeMs: Long) = GZIPOutputStream(File(dir, "uk-fuel.tsv.gz").outputStream()).bufferedWriter().use {
        it.write("DMFUEL01\t${madeMs / 1000}\n53.5\t-2.1\tA\t135.9\t145.9\t142.9\t\n53.51\t-2.1\tB\t139.9\t\t149.9\tc\n53.52\t-2.1\tC\t129.9\t\t\t\nrubbish\n53.53\t-2.1\tD\t9999\t\t150.0\t\n")
    }

    @Test fun fuel_costs_what_the_list_says_and_an_old_list_says_nothing() {
        var now = 1_800_000_000_000L
        prices(now)
        val f = FuelPrices(dir) { now }.apply { readKept() }
        assertEquals(135.9, f.pence(53.5003, -2.1001, Vehicle.Fuel.Petrol)!!, 0.001)
        assertEquals(149.9, f.pence(53.51, -2.1, Vehicle.Fuel.Diesel)!!, 0.001)
        assertNull("not sold there", f.pence(53.52, -2.1, Vehicle.Fuel.Diesel))
        assertNull("a price nobody has", f.pence(53.53, -2.1, Vehicle.Fuel.Petrol))
        assertNull("another place", f.pence(53.505, -2.1, Vehicle.Fuel.Petrol))
        assertEquals("the middle one round about", 135.9, f.usual(53.5, -2.1, Vehicle.Fuel.Petrol)!!, 0.001)
        assertEquals("135.9p", FuelPrices.text(135.9))
        now += 49 * 3_600_000L
        assertNull("two days old", f.pence(53.5, -2.1, Vehicle.Fuel.Petrol))
        // 40 miles at 40 to the gallon: a gallon, 4.546 litres.
        assertEquals(4.54609 * 1.359, JourneyCost.fuel(40 * 1609.344, 40, 135.9)!!, 0.01)
    }

    // ---- reports from others: from anybody, so only what fits

    @Test fun a_report_that_does_not_fit_is_left_out() {
        fun o(s: String) = SharedReports.read(JSONObject(s))
        val good = """"kind":"Crash","road":"M60 <b>","lat":53.4,"lon":-2.1,"seen":1000,"heading":90,"drivers":3"""
        o("{$good}")!!.let { assertEquals(SharedHazards.Kind.Crash, it.kind); assertEquals("M60 b", it.road); assertEquals(90.0, it.headingDeg!!, 0.0) }
        assertNull("not in the UK", o("{${good.replace("53.4", "40.0")}}"))
        assertNull("no such kind", o("{${good.replace("Crash", "Party")}}"))
        assertEquals("https://a.example/x", SharedReports.address(" https://a.example/x/ "))
        for (bad in listOf("http://a.example", "https://a.example/?x=1", "a.example", "", "https://a.example/ b")) assertNull(bad, SharedReports.address(bad))
    }

    // ---- files

    @Test fun a_route_to_a_file_and_back() {
        val r = SavedRoute("Fish & <chips>", null, listOf(SavedPlace("Stop", "", 53.1, -2.0)), SavedPlace("End", "", 53.2, -2.1))
        val x = r.copy(from = SavedPlace("Start", "", 53.0, -2.0))
        val back = GpxRoute.read(GpxRoute.write(x).byteInputStream(), "f.gpx")!!
        assertEquals(x.name, back.name); assertEquals(listOf("Start", "Stop", "End"), listOf(back.from!!.name) + back.stops.map { it.name } + back.to.name)
        assertEquals(x, SavedRoute.read(x.text())!!.copy(stops = x.stops))
        val long = "<gpx><trk><trkseg>" + (0..5000).joinToString("") { "<trkpt lat=\"${53 + it * 0.0001}\" lon=\"-2\"/>" } + "</trkseg></trk></gpx>"
        assertEquals("of a long line only some", 10, GpxRoute.read(long.byteInputStream(), "walk.gpx")!!.stops.size)
        assertNull(GpxRoute.read("<gpx/>".byteInputStream(), "x.gpx"))
    }

    @Test fun the_driving_record_counts_right() {
        val t = DrivingRecord.Tally()
        var s = 0.0
        repeat(120) { t.add(s++, 20.0, it >= 90, true) }
        t.add(s++, 14.0, false, true); t.add(s++, 8.0, false, true) // one stop, felt by all
        val d = t.done(1_000)
        assertEquals(119 * 20.0 + 22, d.metres, 1.0); assertEquals(30.0, d.overS, 0.1); assertEquals(1, d.hard)
        val r = DrivingRecord(File(dir, "driving.jsonl")); r.add(d); r.add(d.copy(metres = 100.0))
        assertEquals("a move round the car park is no drive", 1, r.read().size)
        assertEquals("Hard braking 1 time", DrivingRecord.lines(r.read(), 2_000)[2])
    }

    @Test fun why_android_ended_the_app_is_kept_once() {
        val am = shadowOf(c.getSystemService(ActivityManager::class.java))
        for ((why, at) in listOf(android.app.ApplicationExitInfo.REASON_CRASH_NATIVE to 1_000L, android.app.ApplicationExitInfo.REASON_USER_REQUESTED to 2_000L))
            am.addApplicationExitInfo(org.robolectric.shadows.ShadowActivityManager.ApplicationExitInfoBuilder.newBuilder().setProcessName(c.packageName).setReason(why).setTimestamp(at).build())
        ExitLog.read(c); ExitLog.read(c)
        val all = if (CrashLog.file(c).exists()) CrashLog.file(c).readText() else ""
        assertEquals("a crash of the engine, once; closing it by hand is none", listOf(1, 0), listOf(Regex("The engine crashed").findAll(all).count(), Regex("did not answer").findAll(all).count()))
    }

    @Test fun a_key_in_the_clear_from_long_ago_still_opens() { assertEquals("abc", SecretBox.open("abc")); assertEquals("", SecretBox.open("")); assertEquals("damaged: blank, not a crash", "", SecretBox.open(SecretBox.PREFIX + "x")); assertEquals("", SecretBox.seal("")) }

    // ---- on the phone's home screen

    @Test fun the_widget_and_the_icon_s_menu() {
        val zone = ZoneId.of("Europe/London")
        fun ms(d: Int, h: Int, m: Int) = ZonedDateTime.of(2026, 12, d, h, m, 0, 0, zone).toInstant().toEpochMilli()
        fun plan(at: Long) = PlannedDrive("a", SavedRoute("Work", null, emptyList(), SavedPlace("Work", "", 53.4, -2.2)), at, null)
        assertEquals("Where to?" to "No drive planned", LeaveWidget.words(null, 0, zone))
        assertEquals("Leave 17:05" to "For Work", LeaveWidget.words(plan(ms(30, 17, 5)), ms(30, 9, 0), zone))
        assertEquals("Leave 07:40" to "Tomorrow, for Work", LeaveWidget.words(plan(ms(31, 7, 40)), ms(30, 23, 0), zone))
        assertEquals("Leave 07:40" to "Thursday, for Work", LeaveWidget.words(plan(ms(31, 7, 40)), ms(28, 23, 0), zone))
        val v = Settings(c).also { it.update { s -> s.copy(home = SavedPlace("Home", "", 53.4, -2.2)) } }.values.value
        Shortcuts.update(c, v)
        assertEquals(listOf("Home"), c.getSystemService(android.content.pm.ShortcutManager::class.java).dynamicShortcuts.map { it.shortLabel.toString() })
        assertEquals("Your car", Shortcuts.place(v.copy(parked = SavedPlace("Mill Lane", "", 1.0, 1.0)), Shortcuts.CAR)!!.name)
        assertNull(Shortcuts.place(v, "elsewhere"))
    }

    @Test fun how_old_the_map_is() {
        val day = LocalDate.of(2026, 12, 31)
        assertEquals(2, Ready.mapDays("2026-12-29", day)); assertEquals(2, Ready.mapDays("20261229T10", day)); assertNull(Ready.mapDays("", day)); assertNull(Ready.mapDays("2026-13-45", day))
        assertNotNull(day)
    }
}
