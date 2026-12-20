package com.drivemate.app.car

import androidx.car.app.CarContext
import androidx.car.app.Screen
import androidx.car.app.model.Action
import androidx.car.app.model.ItemList
import androidx.car.app.model.Row
import androidx.car.app.model.SearchTemplate
import androidx.car.app.model.Template
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Search
import com.drivemate.app.ui.distanceText
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Search on the car screen (offline; the car's keyboard or voice, when parked). */
class CarSearchScreen(car: CarContext) : Screen(car) {
    private val app = car.applicationContext as DriveMateApp
    private var results: List<Search.Result> = emptyList()
    private var job: Job? = null
    private var loading = false

    override fun onGetTemplate(): Template {
        val list = ItemList.Builder()
        if (!app.routing.ready()) list.setNoItemsMessage("Download the offline data on the phone first")
        else list.setNoItemsMessage("Places, streets and postcodes, offline")
        for (r in results.take(6)) {
            val row = Row.Builder().setTitle(r.name)
            val area = listOfNotNull(r.area.takeIf { it.isNotEmpty() }, r.distanceM.takeIf { it >= 0 }?.let { distanceText(it) })
            if (area.isNotEmpty()) row.addText(area.joinToString(" · "))
            row.setOnClickListener { pick(SavedPlace(r.name, r.area, r.lat, r.lon)) }
            list.addItem(row.build())
        }
        return SearchTemplate.Builder(object : SearchTemplate.SearchCallback {
            override fun onSearchTextChanged(text: String) = find(text, 250)
            override fun onSearchSubmitted(text: String) = find(text, 0)
        })
            .setHeaderAction(Action.BACK)
            .setSearchHint("Where to?")
            .setShowKeyboardByDefault(true)
            .setLoading(loading)
            .setItemList(list.build())
            .build()
    }

    private fun find(text: String, wait: Long) {
        job?.cancel()
        job = lifecycleScope.launch {
            delay(wait)
            val e = app.gps.state.value.estimate
            results = if (text.trim().length < 2) emptyList() else withContext(Dispatchers.Default) { app.routing.search(text, e?.lat, e?.lon, app.settings.values.value.addresses) }
            invalidate()
        }
    }

    private fun pick(p: SavedPlace) {
        val e = app.gps.state.value.estimate ?: return
        app.routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, app.settings.values.value.avoid)
        screenManager.push(CarPreviewScreen(carContext))
    }
}
