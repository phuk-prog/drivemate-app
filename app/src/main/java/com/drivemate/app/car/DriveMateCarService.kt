package com.drivemate.app.car

import android.content.Intent
import android.content.pm.ApplicationInfo
import androidx.car.app.CarAppService
import androidx.car.app.Screen
import androidx.car.app.Session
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
