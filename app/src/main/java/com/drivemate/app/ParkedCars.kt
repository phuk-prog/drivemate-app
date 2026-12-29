package com.drivemate.app

import com.drivemate.app.data.SavedPlace
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Where each car was left, and when it is driven again. */
internal class ParkedCars(private val app: DriveMateApp) {
    /** The car [car] stands at [place] from now on. [accuracyM]: how far off that may be; 0 when the driver put it there. */
    fun leave(car: String, place: SavedPlace, accuracyM: Double, walk: SavedPlace?) {
        val now = System.currentTimeMillis()
        app.settings.update { it.copy(parked = place, parkedMs = now, walkTo = walk, carsLeft = it.carsLeft + (car to com.drivemate.app.data.CarPin(car, place, now, accuracyM))) }
    }

    /**
     * Under way again. Only the pin of the car that is driven goes: the one whose Bluetooth is connected, or the one this drive starts
     * beside. A lift in somebody else's car does not lose one's own.
     */
    fun drivenAway() {
        val v = app.settings.values.value
        val e = app.gps.state.value.here
        val car = app.voice.car.value
        val gone = v.carsLeft.filter { (name, p) -> (name.isNotEmpty() && name == car) || (e != null && com.drivemate.app.engine.Engine.distanceM(e.lat, e.lon, p.place.lat, p.place.lon) < 150) }.keys
        val left = v.carsLeft - gone
        if (gone.isEmpty() && v.carsLeft.isNotEmpty()) return
        val next = left.values.maxByOrNull { it.atMs }
        app.settings.update { it.copy(carsLeft = left, parked = next?.place, parkedMs = next?.atMs ?: 0, walkTo = null) }
    }

    /** The Bluetooth of [car] went. By itself that says little (a flat phone, a filling station); with the car standing still near the end of a drive, or on none, it is left. */
    fun gone(car: String) {
        if (!app.settings.values.value.parkOnDisconnect) return
        val e = app.gps.state.value.estimate ?: return
        if (!e.sure || e.speedMps > 1.0) return
        val d = app.routing.drive.value
        if (d != null && (d.ui.value.state?.let { !it.arrived && it.remainingM > 300 } != false)) return
        app.scope.launch(Dispatchers.IO) {
            val road = app.routing.roadAt(e.lat, e.lon, Double.NaN)
            withContext(Dispatchers.Main) { leave(car, SavedPlace(road.ifBlank { "Where you left it" }, "", e.lat, e.lon), e.accuracyM, app.settings.values.value.walkTo) }
        }
    }
}
