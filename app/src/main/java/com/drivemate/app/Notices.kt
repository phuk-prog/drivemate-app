package com.drivemate.app

import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context

/** What all notifications share: their numbers, so that no two have the same, their small picture, and whether Android would show one. */
internal object Notices {
    const val DRIVE = 1
    const val CAR = 2
    const val STOPPED = 3
    const val DASHCAM = 4

    /** White on nothing: Android takes only its shape. */
    val ICON = R.drawable.ic_notice

    fun manager(context: Context): NotificationManager = context.getSystemService(NotificationManager::class.java)

    /** Makes the channel, and says whether a notification in it would be seen: the driver can turn off all of them, or one kind. */
    fun ready(context: Context, channel: String, name: String, importance: Int): Boolean {
        val nm = manager(context)
        nm.createNotificationChannel(NotificationChannel(channel, name, importance))
        return nm.areNotificationsEnabled() && nm.getNotificationChannel(channel)?.importance != NotificationManager.IMPORTANCE_NONE
    }
}
