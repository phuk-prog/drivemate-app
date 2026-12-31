package com.drivemate.app.dashcam

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import android.util.Log
import com.drivemate.app.DriveMateApp
import com.drivemate.app.MainActivity
import com.drivemate.app.R

/**
 * Says "Dashcam is recording" while it is, and lets it go on with the app off the screen. A service of its own, apart from the one that
 * keeps the directions going, so that a refusal by Android stops the camera only.
 */
class DashcamService : Service() {
    private val cam get() = (application as DriveMateApp).dashcam

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == STOP) {
            cam.endForThisDrive()
            stopSelf()
            return START_NOT_STICKY
        }
        try {
            val sound = intent?.getBooleanExtra(SOUND, false) == true
            getSystemService(NotificationManager::class.java).createNotificationChannel(NotificationChannel(CHANNEL, "Dashcam", NotificationManager.IMPORTANCE_LOW))
            val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP), PendingIntent.FLAG_IMMUTABLE)
            val stop = PendingIntent.getService(this, 1, Intent(this, DashcamService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
            val n = Notification.Builder(this, CHANNEL)
                .setSmallIcon(com.drivemate.app.Notices.ICON)
                .setContentTitle("Dashcam is recording")
                .setContentText(if (sound) "Video and sound, kept on this phone" else "Video without sound, kept on this phone")
                .setContentIntent(open)
                .setOngoing(true)
                .addAction(Notification.Action.Builder(null, "Stop", stop).build())
                .build()
            startForeground(com.drivemate.app.Notices.DASHCAM, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA or (if (sound) ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE else 0))
            cam.held = true
        } catch (e: Exception) {
            // Not allowed now: it films only while the app is on the screen.
            Log.w("Dashcam", "No notification", e)
            cam.held = false
            stopSelf()
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        cam.held = false
        super.onDestroy()
    }

    companion object {
        private const val CHANNEL = "dashcam"
        private const val STOP = "com.drivemate.app.dashcam.STOP"
        const val SOUND = "sound"
    }
}
