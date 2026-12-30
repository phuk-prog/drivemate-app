package com.drivemate.app.car

import androidx.car.app.CarContext
import androidx.car.app.CarToast
import androidx.car.app.Screen
import androidx.car.app.model.Action
import androidx.car.app.model.ItemList
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.VehicleKind
import com.drivemate.app.online.FuelPrices
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.ui.distanceText
import com.drivemate.app.ui.extraText
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Fuel on the car's screen, or chargers for an electric car: along the way on a drive, else round about. The cheapest known price first. */
class CarFuelScreen(car: CarContext) : Screen(car) {
    private class Found(val place: SavedPlace, val under: String, val pence: Double?)

    private val app = car.applicationContext as DriveMateApp
    private val kind = if (app.choices().vehicle.kind == VehicleKind.Electric) NearbyKind.Charging else NearbyKind.Fuel
    private var found: List<Found>? = null

    init { lifecycleScope.launch { found = look(); invalidate() } }

    private suspend fun look(): List<Found> = runCatching {
        val e = app.gps.state.value.here ?: return emptyList()
        val d = app.routing.drive.value
        val u = d?.ui?.value
        val all = if (d != null && u != null)
            app.routing.onTheWay(kind.offlineKinds, d.routePoints(), d.alongM(), doubleArrayOf(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN), doubleArrayOf(u.toLat, u.toLon), d.stops(), d.avoid,
                price = if (kind == NearbyKind.Fuel) app::fuelPence else null)
                .map { Found(SavedPlace(it.place.name.ifBlank { kind.label }, it.place.area, it.place.lat, it.place.lon), "${distanceText(it.aheadM)} ahead · ${extraText(it.extraS)}", app.fuelPence(it.place.lat, it.place.lon)) }
        else withContext(Dispatchers.IO) { app.routing.nearby(kind.offlineKinds, e.lat, e.lon) }
            .map { Found(SavedPlace(it.name.ifBlank { kind.label }, it.area, it.lat, it.lon), distanceText(it.distanceM), app.fuelPence(it.lat, it.lon)) }
        // The nearest two whatever they cost, then by price.
        (all.take(2) + all.drop(2).sortedBy { it.pence ?: Double.MAX_VALUE }).take(6).sortedBy { it.pence ?: Double.MAX_VALUE }
    }.getOrElse { if (it is kotlinx.coroutines.CancellationException) throw it else emptyList() }

    override fun onGetTemplate(): Template {
        val b = ListTemplate.Builder().setTitle(if (kind == NearbyKind.Fuel) "Fuel" else "Charging").setHeaderAction(Action.BACK)
        val l = found ?: return b.setLoading(true).build()
        val list = ItemList.Builder().setNoItemsMessage("None found that the map knows of")
        for (f in l) list.addItem(Row.Builder().setTitle((f.pence?.let { FuelPrices.text(it) + " · " } ?: "") + f.place.name).addText(f.under).setOnClickListener { pick(f.place) }.build())
        return b.setSingleList(list.build()).build()
    }

    private fun pick(p: SavedPlace) {
        val d = app.routing.drive.value
        if (d == null) {
            val e = app.gps.state.value.here ?: return
            app.routing.trip.value = null
            app.routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, app.settings.values.value.avoid)
            screenManager.push(CarPreviewScreen(carContext))
            return
        }
        lifecycleScope.launch {
            val error = d.off { addStop(p) }
            CarToast.makeText(carContext, error ?: "Stop added", CarToast.LENGTH_LONG).show()
            if (error == null) screenManager.pop()
        }
    }
}
