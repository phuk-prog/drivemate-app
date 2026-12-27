package com.drivemate.app.car

import androidx.car.app.CarContext
import androidx.car.app.Screen
import androidx.car.app.model.Action
import androidx.car.app.model.ItemList
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace

/** Home, Work and recent places on the car screen. */
class CarPlacesScreen(car: CarContext) : Screen(car) {
    private val app = car.applicationContext as DriveMateApp

    override fun onGetTemplate(): Template {
        val v = app.settings.values.value
        val list = ItemList.Builder().setNoItemsMessage("Set Home and Work on the phone; recent places show here too")
        val places = listOfNotNull(v.home?.let { "Home" to it }, v.work?.let { "Work" to it }) + v.recents.take(5).map { it.name to it }
        for ((title, p) in places) {
            val row = Row.Builder().setTitle(title)
            if (title != p.name) row.addText(p.name) else if (p.area.isNotEmpty()) row.addText(p.area)
            row.setOnClickListener { go(p) }
            list.addItem(row.build())
        }
        return ListTemplate.Builder().setTitle("Places").setHeaderAction(Action.BACK).setSingleList(list.build()).build()
    }

    private fun go(p: SavedPlace) {
        val e = app.gps.state.value.here ?: return
        app.routing.trip.value = null // another trip: as in Settings
        app.routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, app.settings.values.value.avoid)
        screenManager.push(CarPreviewScreen(carContext))
    }
}
