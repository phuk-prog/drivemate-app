package com.drivemate.app

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import androidx.car.app.notification.CarAppExtender
import androidx.core.app.NotificationCompat
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.arrivalText
import com.drivemate.app.ui.turnDistanceText

/**
 * The notification of a drive: the next turn and how far it is, on the lock screen, in the status bar (Android 16's Live Updates) and at the
 * edge of the car's screen while another app is on it. And the one that says a drive has stopped by itself.
 */
object DriveNotice {
    const val ID = Notices.DRIVE
    private const val STOPPED = Notices.STOPPED
    private const val CHANNEL = "driving"
    private const val STOPPED_CHANNEL = "drive-stopped"

    /** What is in it: a new one is shown only when this changes. */
    data class Words(val title: String, val text: String, val short: String = "", /** How much of the way is done, in hundredths. */ val done: Int = -1)

    fun words(ui: DriveController.Ui, destination: String): Words {
        val s = ui.state ?: return Words("Driving to $destination", "Finding your position")
        val secs = s.remainingS + (ui.trafficDelayS ?: 0.0)
        val there = "Arrive ${arrivalText(secs)} · $destination"
        val whole = s.alongM + s.remainingM
        val done = if (whole > 0) (100 * s.alongM / whole).toInt().coerceIn(0, 100) else 0
        val step = ui.steps.getOrNull(s.stepIndex)
        return when {
            s.arrived -> Words("You have arrived", destination, done = 100)
            s.offRoute -> Words("Finding a new route", there, done = done)
            s.turnRound -> Words("Turn round where it is safe", there, done = done)
            step == null -> Words("Driving to $destination", there, done = done)
            else -> turnDistanceText(s.toReadyM).let { Words("$it · ${step.text}", there, it, done) }
        }
    }

    private fun open(context: Context, code: Int) = PendingIntent.getActivity(
        context, code, Intent(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE,
    )

    private fun manager(context: Context) = context.getSystemService(NotificationManager::class.java)

    fun build(context: Context, w: Words): Notification {
        manager(context).createNotificationChannel(NotificationChannel(CHANNEL, "Driving", NotificationManager.IMPORTANCE_LOW))
        val b = NotificationCompat.Builder(context, CHANNEL)
            .setSmallIcon(Notices.ICON)
            .setContentTitle(w.title).setContentText(w.text)
            .setContentIntent(open(context, 0))
            .setOngoing(true).setOnlyAlertOnce(true).setShowWhen(false)
            .setCategory(NotificationCompat.CATEGORY_NAVIGATION)
            .setVisibility(NotificationCompat.VISIBILITY_PUBLIC)
        if (w.done >= 0) {
            b.setStyle(NotificationCompat.ProgressStyle().setProgress(w.done)).setRequestPromotedOngoing(true)
            if (w.short.isNotEmpty()) b.setShortCriticalText(w.short)
            // In the car it shows only while something else is on the screen: the car leaves it out where the map is.
            b.extend(CarAppExtender.Builder().setContentTitle(w.title).setContentText(w.text).setImportance(NotificationManager.IMPORTANCE_HIGH).build())
        }
        return b.build()
    }

    fun update(context: Context, w: Words) = manager(context).notify(ID, build(context, w))

    /** The drive was cut off, and nobody has told the driver: with a sound. */
    fun stopped(context: Context, destination: String) {
        manager(context).createNotificationChannel(NotificationChannel(STOPPED_CHANNEL, "A drive has stopped by itself", NotificationManager.IMPORTANCE_HIGH))
        manager(context).notify(STOPPED, NotificationCompat.Builder(context, STOPPED_CHANNEL).setSmallIcon(Notices.ICON)
            .setContentTitle("DriveMate stopped. Tap to carry on").setContentText("Your drive to $destination is still here")
            .setContentIntent(open(context, STOPPED)).setAutoCancel(true).setCategory(NotificationCompat.CATEGORY_ERROR).setTimeoutAfter(30 * 60_000L)
            .extend(CarAppExtender.Builder().setImportance(NotificationManager.IMPORTANCE_HIGH).build()).build())
    }

    fun going(context: Context) = manager(context).cancel(STOPPED)
}
