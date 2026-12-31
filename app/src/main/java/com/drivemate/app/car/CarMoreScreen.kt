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
import com.drivemate.app.data.VehicleKind
import kotlinx.coroutines.launch

/** What can be done on the way, on the car's screen: a short list, each of its lines one tap or two. */
class CarMoreScreen(car: CarContext, private val page: Page = Page.All) : Screen(car) {
    enum class Page { All, Blocked, Report }

    private val app = car.applicationContext as DriveMateApp

    override fun onGetTemplate(): Template {
        val list = ItemList.Builder()
        fun row(title: String, under: String = "", more: Boolean = false, then: () -> Unit) = list.addItem(Row.Builder().setTitle(title).apply { if (under.isNotEmpty()) addText(under) }.setBrowsable(more).setOnClickListener(then).build())
        when (page) {
            Page.All -> {
                row("Say again", "The last direction, once more") { app.voice.again(); screenManager.pop() }
                row("Road ahead is blocked", "Finds a way round", more = true) { screenManager.push(CarMoreScreen(carContext, Page.Blocked)) }
                row("Report something here", more = true) { screenManager.push(CarMoreScreen(carContext, Page.Report)) }
                val electric = app.choices().vehicle.kind == VehicleKind.Electric
                row(if (electric) "Charge on the way" else "Fuel on the way", more = true) { screenManager.push(CarFuelScreen(carContext)) }
                row("Why this way?") { tell(app.routing.drive.value?.why.orEmpty().ifEmpty { "It is the quickest way that was found." }); screenManager.pop() }
            }
            Page.Blocked -> for ((name, metres) in listOf("550 yards" to 503.0, "Half a mile" to 805.0, "1 mile" to 1609.0)) row(name) {
                CarToast.makeText(carContext, "Looking for a way round…", CarToast.LENGTH_LONG).show()
                app.scope.launch { app.blockAhead(metres) } // says what came of it
                screenManager.popToRoot()
            }
            Page.Report -> for (kind in listOf("Crash", "Blocked lane", "Something on the road", "Flood", "Traffic", "Mobile speed camera")) row(kind) {
                val done = app.markHere(kind)
                CarToast.makeText(carContext, "$kind. ${done.substringBefore(".")}", CarToast.LENGTH_LONG).show()
                screenManager.popToRoot()
            }
        }
        return ListTemplate.Builder().setTitle(when (page) { Page.All -> "On the way"; Page.Blocked -> "How much is blocked?"; Page.Report -> "What is here?" }).setHeaderAction(Action.BACK).setSingleList(list.build()).build()
    }

    private fun tell(words: String) = app.voice.say(words, always = true)
}
