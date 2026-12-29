package com.drivemate.app

import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Keeps the drive going (GPS, directions, voice) with the phone locked or in
 * the car with Android Auto: a foreground service with the drive's notification.
 */
class NavigationService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val app = application as DriveMateApp
        val d = app.routing.drive.value
        if (intent == null && d == null && app.free.value == null) {
            // Android closed the app in the middle of a drive and has only now started it again. From here it may not use the location, so the
            // drive cannot go on by itself: the driver is told, and a tap carries on.
            app.scope.launch {
                withContext(Dispatchers.IO) { app.trips.left() }?.let { DriveNotice.stopped(app, it.to.name) }
                stopSelf(startId)
            }
            return START_NOT_STICKY
        }
        val words = if (d != null) DriveNotice.words(d.ui.value, d.destinationName) else DriveNotice.Words("Driving with no destination", "Speed limits and cameras, no route")
        startForeground(DriveNotice.ID, DriveNotice.build(this, words), ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION)
        return START_STICKY
    }
}
