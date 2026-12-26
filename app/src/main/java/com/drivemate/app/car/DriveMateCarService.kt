package com.drivemate.app.car

import android.content.Intent
import android.content.pm.ApplicationInfo
import androidx.car.app.CarAppService
import androidx.car.app.Screen
import androidx.car.app.Session
import androidx.car.app.SessionInfo
import androidx.car.app.model.Action
import androidx.car.app.model.ActionStrip
import androidx.car.app.model.Template
import androidx.car.app.navigation.model.NavigationTemplate
import androidx.car.app.validation.HostValidator
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner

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
    override fun onCreateScreen(intent: Intent): Screen {
        val map = CarMap(carContext)
        carContext.getCarService(androidx.car.app.AppManager::class.java).setSurfaceCallback(map)
        lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onDestroy(owner: LifecycleOwner) = map.close()
        })
        (carContext.applicationContext as com.drivemate.app.DriveMateApp).resumeTrip()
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
