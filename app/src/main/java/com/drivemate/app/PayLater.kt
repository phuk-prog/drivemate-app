package com.drivemate.app

import android.app.AlarmManager
import android.app.Notification
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.net.Uri
import com.drivemate.app.data.RouteCharge
import org.json.JSONArray
import org.json.JSONObject
import java.time.Instant
import java.time.LocalDate
import java.time.LocalTime
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/**
 * "Remember to pay": crossings and zones without a barrier, where the driver has to pay afterwards or gets a fine. A notification after the
 * drive, and another on the last day. What was driven through is kept on this phone until it is paid or over. DriveMate cannot see whether
 * something has been paid, nor whether there is an account that pays by itself: it only reminds.
 */
class PayLater : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val app = context.applicationContext as? DriveMateApp ?: return
        if (intent.action == PAID) intent.data?.lastPathSegment?.let { paid(app, it) } else due(app)
    }

    /** [zone]: paid by the day, else by the crossing. [days]: how many days after it the last chance is. */
    private class Way(val days: Long, val zone: Boolean, val pay: String)

    private class Owed(val id: String, val name: String, val price: String, val atMs: Long, val count: Int, val told: Boolean, val lastSaid: Boolean) {
        val way get() = WAYS.getValue(name)
        val day: LocalDate get() = Instant.ofEpochMilli(atMs).atZone(ZoneId.systemDefault()).toLocalDate()
        val lastDay: LocalDate get() = day.plusDays(way.days)
        fun copy(price: String = this.price, atMs: Long = this.atMs, count: Int = this.count, told: Boolean = this.told, lastSaid: Boolean = this.lastSaid) = Owed(id, name, price, atMs, count, told, lastSaid)
        fun toJson(): JSONObject = JSONObject().put("id", id).put("name", name).put("price", price).put("at", atMs).put("n", count).put("told", told).put("last", lastSaid)
    }

    companion object {
        private const val PAID = "com.drivemate.app.PAID"
        private const val LAST_DAY = "com.drivemate.app.PAY_TODAY"
        private const val CHANNEL = "remember-to-pay"
        /** On the last day, with the evening still to do it. */
        private val REMIND_AT = LocalTime.of(16, 30)

        // Looked up on 29 December 2026 on the sites below.
        private const val CAZ = "https://www.gov.uk/clean-air-zones"
        private const val TFL = "https://tfl.gov.uk/modes/driving/pay-to-drive-in-london"
        private val WAYS = mapOf(
            "Dartford Crossing" to Way(1, false, "https://www.gov.uk/pay-dartford-crossing-charge"),
            "Mersey Gateway and Silver Jubilee Bridge" to Way(1, false, "https://www.merseyflow.co.uk"),
            "Tyne Tunnels" to Way(1, false, "https://www.tt2.co.uk"),
            "Silvertown and Blackwall tunnels" to Way(3, false, TFL),
            "London Congestion Charge" to Way(3, true, TFL),
            "London clean air zone (ULEZ, LEZ)" to Way(3, true, TFL),
            "Birmingham Clean Air Zone" to Way(6, true, CAZ),
            "Bristol Clean Air Zone" to Way(6, true, CAZ),
            "Bath Clean Air Zone" to Way(6, true, CAZ),
            "Sheffield Clean Air Zone" to Way(6, true, CAZ),
            "Newcastle and Gateshead Clean Air Zone" to Way(6, true, CAZ),
            "Oxford Zero Emission Zone" to Way(6, true, "https://www.oxfordshire.gov.uk/residents/roads-and-transport/oxford-zero-emission-zone-zez/check-your-vehicle-and-pay"),
        )

        fun applies(c: RouteCharge) = !c.banned && c.name in WAYS

        private fun prefs(c: Context) = c.getSharedPreferences("pay-later", Context.MODE_PRIVATE)

        private fun all(c: Context): List<Owed> = runCatching {
            val a = JSONArray(prefs(c).getString("owed", "[]"))
            (0 until a.length()).map { a.getJSONObject(it) }.map { Owed(it.getString("id"), it.getString("name"), it.optString("price"), it.getLong("at"), it.optInt("n", 1), it.optBoolean("told"), it.optBoolean("last")) }.filter { it.name in WAYS }
        }.getOrDefault(emptyList())

        private fun keep(c: Context, l: List<Owed>) = prefs(c).edit().putString("owed", JSONArray(l.map { it.toJson() }).toString()).apply()

        /** The car has driven into it, just now. */
        @Synchronized
        fun drove(app: Context, charge: RouteCharge, nowMs: Long = System.currentTimeMillis()) {
            val way = WAYS[charge.name] ?: return
            val price = if (charge.highPence < 0) "" else if (charge.lowPence == charge.highPence) RouteCharge.pounds(charge.highPence) else "${RouteCharge.pounds(charge.lowPence)} to ${RouteCharge.pounds(charge.highPence)}"
            val list = all(app)
            val today = Instant.ofEpochMilli(nowMs).atZone(ZoneId.systemDefault()).toLocalDate()
            val same = list.firstOrNull { it.name == charge.name && it.day == today }
            keep(app, when {
                same == null -> list + Owed("${charge.name.hashCode().toUInt()}-$today", charge.name, price, nowMs, 1, told = false, lastSaid = false)
                // A new route on the way through finds it again: that is the same crossing.
                way.zone || nowMs - same.atMs < 20 * 60_000 -> return
                else -> list.map { if (it === same) it.copy(atMs = nowMs, count = it.count + 1, told = false) else it }
            })
        }

        @Synchronized
        private fun paid(app: Context, id: String) {
            keep(app, all(app).filterNot { it.id == id })
            app.getSystemService(NotificationManager::class.java).cancel(id.hashCode())
        }

        @Synchronized
        fun forget(app: Context) {
            val nm = app.getSystemService(NotificationManager::class.java)
            all(app).forEach { nm.cancel(it.id.hashCode()) }
            keep(app, emptyList())
        }

        fun count(app: Context) = all(app).size

        /** Says what is new since the last drive and what has its last day today, and sets the alarm for the next. Not on a drive. */
        @Synchronized
        fun due(app: DriveMateApp) = due(app, app.settings.values.value.payReminders, app.routing.drive.value != null)

        /** Whether a reminder would be seen. */
        fun seen(context: Context) = Notices.ready(context, CHANNEL, "Remember to pay", NotificationManager.IMPORTANCE_HIGH)

        @Synchronized
        internal fun due(app: Context, wanted: Boolean, driving: Boolean, nowMs: Long = System.currentTimeMillis()) {
            if (!wanted) return
            val now = Instant.ofEpochMilli(nowMs).atZone(ZoneId.systemDefault())
            val today = now.toLocalDate()
            // Nobody would see it: it stays to be told, for when notifications are on again.
            val hidden = !seen(app)
            val left = all(app).filter { it.lastDay >= today }.map { o ->
                val last = o.lastDay == today && now.toLocalTime() >= REMIND_AT
                if (hidden || driving || (o.told && (!last || o.lastSaid))) return@map o
                show(app, o, today)
                o.copy(told = true, lastSaid = o.lastSaid || last)
            }
            keep(app, left)
            val next = left.filter { !it.lastSaid }.minOfOrNull { it.lastDay } ?: return
            val at = maxOf(next.atTime(REMIND_AT).atZone(ZoneId.systemDefault()).toInstant().toEpochMilli(), nowMs + 15 * 60_000)
            app.getSystemService(AlarmManager::class.java).setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, at,
                PendingIntent.getBroadcast(app, 0, Intent(app, PayLater::class.java).setAction(LAST_DAY), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))
        }

        private fun by(o: Owed, today: LocalDate) = when (o.lastDay) { today -> "today, before midnight"; today.plusDays(1) -> "tomorrow, before midnight"; else -> o.lastDay.format(DateTimeFormatter.ofPattern("EEEE d MMMM", Locale.UK)) + ", before midnight" }

        /** What no notification has told of, as they are off: said on the screen before the next drive instead. */
        fun untold(context: Context, wanted: Boolean, today: LocalDate = LocalDate.now()): List<String> =
            if (!wanted || seen(context)) emptyList() else all(context).filter { it.lastDay >= today }.map { "Still to pay from ${if (it.day == today) "today" else it.day.format(DateTimeFormatter.ofPattern("EEEE", Locale.UK))}: ${it.name}, by ${by(it, today)}" }

        private fun show(context: Context, o: Owed, today: LocalDate) {
            val nm = context.getSystemService(NotificationManager::class.java)
            val by = by(o, today)
            val words = (if (o.count > 1) "You went through ${o.count} times on " else "You went through on ") + o.day.format(DateTimeFormatter.ofPattern("EEEE", Locale.UK)) + "." +
                (if (o.price.isEmpty()) "" else " About ${o.price}${if (o.way.zone) " for the day" else " each time"}.") + " Pay by $by. Nothing to do if you have an account or need not pay."
            fun action(name: String) = Intent(context, PayLater::class.java).setAction(name).setData(Uri.parse("drivemate:pay/${o.id}"))
            val pay = PendingIntent.getActivity(context, o.id.hashCode(), Intent(Intent.ACTION_VIEW, Uri.parse(o.way.pay)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
            val done = PendingIntent.getBroadcast(context, 0, action(PAID), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
            nm.notify(o.id.hashCode(), Notification.Builder(context, CHANNEL).setSmallIcon(Notices.ICON).setContentTitle("Remember to pay: ${o.name}")
                .setContentText("Pay by $by").setStyle(Notification.BigTextStyle().bigText(words)).setContentIntent(pay).setAutoCancel(true)
                .addAction(Notification.Action.Builder(null, "Pay", pay).build()).addAction(Notification.Action.Builder(null, "Paid", done).build()).build())
        }
    }
}
