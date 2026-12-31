package com.drivemate.app

import android.app.AlarmManager
import android.app.Notification
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.net.Uri
import com.drivemate.app.data.PlannedDrive
import com.drivemate.app.data.TripBook
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/**
 * "Time to leave": a notification some 15 minutes before a planned drive. Android chooses the exact minute, to save the battery. Set again
 * after the phone restarts and after the app is updated, which both make Android forget it.
 */
class TripAlarm : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val app = context.applicationContext as? DriveMateApp ?: return
        schedule(app)
    }

    companion object {
        private const val REMIND = "com.drivemate.app.REMIND"
        private const val CHANNEL = "time-to-leave"
        const val PLAN = "plan"

        private fun pending(context: Context, id: String): PendingIntent =
            PendingIntent.getBroadcast(context, 0, Intent(context, TripAlarm::class.java).setAction(REMIND).setData(Uri.parse("drivemate:plan/$id")), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)

        /** Says what is due and sets the alarm for each of the rest. */
        fun schedule(app: DriveMateApp) = schedule(app, app.book)

        internal fun schedule(app: Context, book: TripBook, now: Long = System.currentTimeMillis()) {
            val alarms = app.getSystemService(AlarmManager::class.java)
            for (p in book.all.value.planned) {
                if (p.said || p.leaveMs < now - 30 * 60_000L) continue
                if (p.remindMs <= now) {
                    // Not shown, as notifications are off: it stays due, should they come on before it is time.
                    if (Notices.ready(app, CHANNEL, "Time to leave", NotificationManager.IMPORTANCE_HIGH)) {
                        book.said(p)
                        show(app, p)
                    }
                } else alarms.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, p.remindMs, pending(app, p.id))
            }
        }

        fun cancel(context: Context, p: PlannedDrive) = context.getSystemService(AlarmManager::class.java).cancel(pending(context, p.id))

        private fun clock(ms: Long) = DateTimeFormatter.ofPattern("HH:mm", Locale.UK).withZone(ZoneId.systemDefault()).format(Instant.ofEpochMilli(ms))

        private fun show(context: Context, p: PlannedDrive) {
            val nm = context.getSystemService(NotificationManager::class.java)
            val open = PendingIntent.getActivity(context, p.id.hashCode(), Intent(context, MainActivity::class.java).putExtra(PLAN, p.id)
                .addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
            val words = "Leave at ${clock(p.leaveMs)}" + (p.arriveMs?.let { " to be there at ${clock(it)}" } ?: "") + ", by the usual traffic. Tap to see the way now."
            nm.notify(p.id.hashCode(), Notification.Builder(context, CHANNEL).setSmallIcon(Notices.ICON).setContentTitle("Time to leave for ${p.route.to.name}")
                .setContentText(words).setStyle(Notification.BigTextStyle().bigText(words)).setContentIntent(open).setAutoCancel(true).build())
        }
    }
}
