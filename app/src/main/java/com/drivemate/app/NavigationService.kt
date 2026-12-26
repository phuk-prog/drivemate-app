package com.drivemate.app

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder

/**
 * Keeps the drive going (GPS, directions, voice) with the phone locked or in
 * the car with Android Auto: a foreground service with a "Driving" notification.
 */
class NavigationService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "Driving", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE,
        )
        val app = application as DriveMateApp
        val to = app.routing.drive.value?.destinationName
        val n = Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.mipmap.ic_launcher)
            .setContentTitle(if (to != null) "Driving to $to" else "Driving with no destination")
            .setContentText(if (to != null) "DriveMate is guiding you" else "Speed limits and cameras, no route")
            .setContentIntent(open)
            .setOngoing(true)
            .setCategory(Notification.CATEGORY_NAVIGATION)
            .build()
        startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION)
        return START_NOT_STICKY
    }

    private companion object {
        const val CHANNEL = "driving"
    }
}
