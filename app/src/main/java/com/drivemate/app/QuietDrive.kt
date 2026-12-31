package com.drivemate.app

import android.app.NotificationManager
import android.content.Context

/**
 * Holds back what other apps would put over the turn card, for as long as a drive lasts: a call or a message comes up at the top of the
 * screen, just where the next turn is. It is the phone's own Do Not Disturb, so who still gets through is what the driver chose there.
 * Only after the driver has turned it on here and allowed it in Android. One that was on already is left alone.
 */
class QuietDrive(context: Context) {
    private val phone = context.getSystemService(NotificationManager::class.java)
    private val kept = context.getSharedPreferences("quietdrive", Context.MODE_PRIVATE)

    fun allowed(): Boolean = phone.isNotificationPolicyAccessGranted

    fun begin(wanted: Boolean) {
        if (!wanted || !allowed()) return end()
        if (phone.currentInterruptionFilter != NotificationManager.INTERRUPTION_FILTER_ALL) return
        // Written down first: should the app be stopped in the middle of a drive, the phone is not left silent.
        kept.edit().putBoolean(OURS, true).commit()
        runCatching { phone.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_PRIORITY) }
    }

    /** Also when the app starts, for a drive that was cut off. */
    fun end() {
        if (!kept.getBoolean(OURS, false)) return
        if (allowed()) runCatching {
            // Changed by hand in the meantime (to total silence, say): that is the driver's now.
            if (phone.currentInterruptionFilter == NotificationManager.INTERRUPTION_FILTER_PRIORITY) phone.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_ALL)
        }
        kept.edit().remove(OURS).apply()
    }

    private companion object { const val OURS = "ours" }
}
