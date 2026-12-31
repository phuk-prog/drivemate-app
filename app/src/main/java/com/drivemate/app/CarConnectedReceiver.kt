package com.drivemate.app

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.bluetooth.BluetoothDevice
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent

/**
 * A car that the driver picked has connected by Bluetooth: a notification asks whether to open DriveMate. Nothing starts by itself, and
 * nothing is shown for any other device, or during a drive.
 */
class CarConnectedReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != BluetoothDevice.ACTION_ACL_CONNECTED) return
        val app = context.applicationContext as? DriveMateApp ?: return
        val name = try {
            intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)?.name
        } catch (_: SecurityException) {
            null // the permission was taken back
        } ?: return
        if (name !in app.settings.values.value.askWhenConnected || app.routing.drive.value != null || app.free.value != null || app.onScreen.value) return
        val nm = context.getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "Your car has connected", NotificationManager.IMPORTANCE_DEFAULT))
        val open = PendingIntent.getActivity(context, 2, Intent(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE)
        nm.notify(Notices.CAR, Notification.Builder(context, CHANNEL).setSmallIcon(Notices.ICON).setContentTitle("$name is connected").setContentText("Tap to open DriveMate")
            .setContentIntent(open).setAutoCancel(true).setTimeoutAfter(10 * 60_000).build())
    }

    private companion object { const val CHANNEL = "car-connected" }
}
