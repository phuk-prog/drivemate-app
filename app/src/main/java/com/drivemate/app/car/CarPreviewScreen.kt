package com.drivemate.app.car

import androidx.car.app.CarContext
import androidx.car.app.Screen
import android.text.SpannableString
import android.text.Spanned
import androidx.car.app.model.Action
import androidx.car.app.model.DurationSpan
import androidx.car.app.model.ItemList
import androidx.car.app.model.MessageTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import androidx.car.app.navigation.model.RoutePreviewNavigationTemplate
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.DriveMateApp
import com.drivemate.app.ui.arrivalText
import com.drivemate.app.ui.distanceText
import com.drivemate.app.ui.reason
import kotlinx.coroutines.launch

/** Up to three routes on the car screen; Go drives the chosen one. */
class CarPreviewScreen(car: CarContext) : Screen(car) {
    private val app = car.applicationContext as DriveMateApp

    init {
        lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onCreate(owner: LifecycleOwner) {
                lifecycleScope.launch {
                    app.routing.preview.collect { p ->
                        val plan = p?.plan
                        if (plan != null) {
                            val sel = plan.options.getOrNull(p.selected)
                            if (sel != null) {
                                app.feed.setRoute(sel.points)
                                app.feed.setAlternatives(plan.options.filter { it.index != p.selected }.map { it.points })
                                app.feed.showRoutes(plan.options.map { it.points }, 0.1f, 0.1f)
                            }
                        }
                        invalidate()
                    }
                }
            }

            override fun onDestroy(owner: LifecycleOwner) {
                // Back without driving: tidy the map.
                if (app.routing.drive.value == null) {
                    app.routing.closePreview()
                    app.feed.setRoute(null)
                }
                app.feed.setAlternatives(null)
                app.feed.follow()
            }
        })
    }

    override fun onGetTemplate(): Template {
        val p = app.routing.preview.value
        val b = RoutePreviewNavigationTemplate.Builder().setHeaderAction(Action.BACK).setTitle(p?.to?.name ?: "Route")
        val plan = p?.plan
        if (p == null || p.planning) return b.setLoading(true).build()
        if (plan == null) {
            // (The route list may not be empty: the car would refuse it.)
            return MessageTemplate.Builder(p.error ?: "No route").setHeaderAction(Action.BACK).setTitle(p.to.name.ifBlank { "Route" }).build()
        }
        val list = ItemList.Builder()
            .setOnSelectedListener { i -> app.routing.select(i) }
            .setSelectedIndex(p.selected.coerceIn(0, plan.options.size - 1))
        for (o in plan.options) {
            val live = p.traffic[o.index]?.delayS
            val delay = live ?: 0.0
            // The car writes the time itself, in its own words; without one it refuses the list.
            val secs = o.secondsWith(live)
            fun timed(rest: String) = SpannableString("  · $rest").apply { setSpan(DurationSpan.create(secs.toLong()), 0, 1, Spanned.SPAN_INCLUSIVE_EXCLUSIVE) }
            val row = Row.Builder().setTitle(timed("arrive ${arrivalText(secs)}"))
            row.addText(distanceText(o.metres) + (app.fuelPounds(o)?.let { " · fuel about ${com.drivemate.app.data.JourneyCost.pounds(it)}" } ?: "") + if (o.via.isNotEmpty()) " · via ${o.via.joinToString(", ")}" else "")
            row.addText(if (o.firstAction.isNotEmpty()) "At the start · ${o.firstAction}" else reason(o, plan.options) + if (delay >= 60) " · traffic +${(delay / 60).toInt()} min" else "")
            if (o.closed) row.setTitle(timed("road closed on this way"))
            list.addItem(row.build())
        }
        return b.setItemList(list.build())
            .setNavigateAction(Action.Builder().setTitle("Go").setOnClickListener { go() }.build())
            .build()
    }

    private fun go() {
        val to = app.routing.preview.value?.to
        val prefs = app.choices()
        val error = app.routing.startDrive(app.voice, prefs.avoid, prefs.sectionFrom, prefs.sectionTo) { pts, marks, lanes -> app.feed.setRoute(pts, marks, lanes) }
        if (error == null) {
            to?.let(app.settings::addRecent)
            screenManager.popToRoot()
        }
    }
}
