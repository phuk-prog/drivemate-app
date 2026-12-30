package com.drivemate.app.car

import android.content.Intent
import android.content.pm.ApplicationInfo
import androidx.car.app.CarAppService
import androidx.car.app.CarToast
import androidx.car.app.Screen
import androidx.car.app.ScreenManager
import androidx.car.app.Session
import androidx.car.app.SessionInfo
import androidx.car.app.model.Action
import androidx.car.app.model.ActionStrip
import androidx.car.app.model.Template
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.validation.HostValidator
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.data.SavedPlace
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull

/** Android Auto: DriveMate on the car's screen, as a navigation app. */
class DriveMateCarService : CarAppService() {
    override fun createHostValidator(): HostValidator =
        if (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0) {
            HostValidator.ALLOW_ALL_HOSTS_VALIDATOR // test builds: the Desktop Head Unit too
        } else {
            HostValidator.Builder(this).addAllowedHosts(androidx.car.app.R.array.hosts_allowlist_sample).build()
        }

    override fun onCreateSession(): Session = CarSession()

    /** Cars with a screen behind the wheel ask for a second one. */
    override fun onCreateSession(sessionInfo: SessionInfo): Session =
        if (sessionInfo.displayType == SessionInfo.DISPLAY_TYPE_CLUSTER) ClusterSession() else CarSession()
}

class CarSession : Session() {
    private val app get() = carContext.applicationContext as com.drivemate.app.DriveMateApp

    override fun onNewIntent(intent: Intent) = ask(intent)

    /** Another app, or the assistant, asks for the way to somewhere: its routes are shown, and the driver presses Go. */
    private fun ask(intent: Intent) {
        val a = com.drivemate.app.data.NavAsk.read(intent) ?: return
        lifecycleScope.launch {
            // The first screen must be there, the offline files, and some idea of where the car is.
            val here = withTimeoutOrNull(30_000) {
                do delay(300) while (app.gps.state.value.here == null || !app.routing.ready())
                app.gps.state.value.here
            }
            val screens = carContext.getCarService(ScreenManager::class.java)
            val place = a.place ?: here?.let { e ->
                withContext(Dispatchers.Default) { app.routing.search(a.words, e.lat, e.lon, app.settings.values.value.addresses) }.firstOrNull()?.let { SavedPlace(it.name, it.area, it.lat, it.lon) }
            }
            if (here == null || place == null) {
                CarToast.makeText(carContext, if (here == null) "DriveMate does not know where you are yet" else "Not found: ${a.words}", CarToast.LENGTH_LONG).show()
                return@launch
            }
            screens.popToRoot()
            app.routing.trip.value = null // another trip: as in Settings
            app.routing.showPreview(place, here.lat, here.lon, here.headingDeg.takeIf { here.speedMps > 3.0 }, app.settings.values.value.avoid)
            screens.push(CarPreviewScreen(carContext))
        }
    }

    override fun onCreateScreen(intent: Intent): Screen {
        val map = CarMap(carContext)
        carContext.getCarService(androidx.car.app.AppManager::class.java).setSurfaceCallback(map)
        lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onDestroy(owner: LifecycleOwner) {
                map.close()
                app.test.on = false
            }
        })
        app.resumeTrip()
        ask(intent)
        return NavScreen(carContext, map)
    }
}

/**
 * Behind the steering wheel: our map with the route on it, following the same drive. The turn, its lanes and the distances come to that
 * screen from the main one (NavigationManager.updateTrip), and the car draws them in its own way: an app may only draw the map there.
 */
class ClusterSession : Session() {
    override fun onCreateScreen(intent: Intent): Screen {
        val map = CarMap(carContext, bare = true)
        carContext.getCarService(androidx.car.app.AppManager::class.java).setSurfaceCallback(map)
        lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onDestroy(owner: LifecycleOwner) = map.close()
        })
        return object : Screen(carContext) {
            // A template must have an action; this screen has no way to press it.
            override fun onGetTemplate(): Template = NavigationTemplate.Builder()
                .setActionStrip(ActionStrip.Builder().addAction(Action.APP_ICON).build()).build()
        }
    }
}
