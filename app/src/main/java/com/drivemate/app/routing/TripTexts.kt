package com.drivemate.app.routing

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.telephony.SmsManager
import androidx.core.content.ContextCompat
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Keeps one person told of this trip by ordinary text messages: no server and no account, and it works where there is no internet. Only for
 * the trip it was asked for, only to the number the driver picked, never where the car is, and never more than [MOST] messages.
 */
class TripTexts(private val context: Context) {
    data class Told(val name: String, val sent: Int, val failed: Boolean = false)

    /** When there is something to say. No phone in it. */
    class Plan {
        var sent = 0
            private set
        private var saidArrivalMs = 0L
        private var saidAtMs = 0L

        fun start(nowMs: Long, arrivalMs: Long): String = say(nowMs, arrivalMs, "On my way. I should arrive at about ${clock(arrivalMs)}. DriveMate on my phone sends this, and again if that changes by much. No need to answer: I am driving.")

        /** Null: nothing worth a message. The last one is kept for the arrival. */
        fun later(nowMs: Long, arrivalMs: Long): String? {
            if (sent == 0 || sent >= MOST - 1 || nowMs - saidAtMs < APART_MS || Math.abs(arrivalMs - saidArrivalMs) < CHANGE_MS) return null
            return say(nowMs, arrivalMs, "Now I should arrive at about ${clock(arrivalMs)}.")
        }

        fun end(arrived: Boolean): String = (if (arrived) "I have arrived." else "I have stopped the directions before the end, so no more of these messages.").also { sent++ }

        private fun say(nowMs: Long, arrivalMs: Long, text: String): String {
            sent++
            saidAtMs = nowMs
            saidArrivalMs = arrivalMs
            return text
        }

        private fun clock(ms: Long) = DateTimeFormatter.ofPattern("HH:mm").format(Instant.ofEpochMilli(ms).atZone(ZoneId.systemDefault()))
    }

    private val _told = MutableStateFlow<Told?>(null)
    /** Who is being told, or null. */
    val told: StateFlow<Told?> = _told.asStateFlow()
    private var number = ""
    private var plan = Plan()

    /** This phone can send texts at all. */
    val possible: Boolean get() = context.packageManager.hasSystemFeature(PackageManager.FEATURE_TELEPHONY_MESSAGING) && asks

    /** The Play Store's edition (the release build) may not ask to send texts by itself: there "Send my arrival time" opens the messages app. */
    private val asks: Boolean by lazy {
        runCatching { context.packageManager.getPackageInfo(context.packageName, PackageManager.PackageInfoFlags.of(PackageManager.GET_PERMISSIONS.toLong())).requestedPermissions.orEmpty().contains(android.Manifest.permission.SEND_SMS) }.getOrDefault(false)
    }
    val allowed: Boolean get() = ContextCompat.checkSelfPermission(context, android.Manifest.permission.SEND_SMS) == PackageManager.PERMISSION_GRANTED

    init {
        ContextCompat.registerReceiver(context, object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) { if (resultCode != android.app.Activity.RESULT_OK) _told.value = _told.value?.copy(failed = true) }
        }, IntentFilter(SENT), ContextCompat.RECEIVER_NOT_EXPORTED)
    }

    fun start(name: String, to: String, arrivalMs: Long, nowMs: Long = System.currentTimeMillis()) {
        number = to
        plan = Plan()
        _told.value = Told(name, 0)
        send(plan.start(nowMs, arrivalMs))
    }

    /** Told every now and then when the trip should end. */
    fun arrival(arrivalMs: Long, nowMs: Long = System.currentTimeMillis()) { if (_told.value != null) plan.later(nowMs, arrivalMs)?.let(::send) }

    /** The trip is over, or the directions are. */
    fun end(arrived: Boolean) {
        if (_told.value == null) return
        send(plan.end(arrived))
        _told.value = null
    }

    /** The driver wants no more of them sent: nothing more goes out, this included. */
    fun stop() { _told.value = null }

    private fun send(text: String) {
        val was = _told.value ?: return
        val ok = allowed && runCatching {
            val sms = context.getSystemService(SmsManager::class.java)
            val parts = sms.divideMessage(text)
            val done = PendingIntent.getBroadcast(context, 0, Intent(SENT).setPackage(context.packageName), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
            sms.sendMultipartTextMessage(number, null, parts, ArrayList(parts.map { done }), null)
        }.isSuccess
        _told.value = was.copy(sent = plan.sent, failed = !ok)
    }

    companion object {
        const val MOST = 5
        const val CHANGE_MS = 10 * 60_000L
        const val APART_MS = 10 * 60_000L
        private const val SENT = "com.drivemate.app.TEXT_SENT"
    }
}
