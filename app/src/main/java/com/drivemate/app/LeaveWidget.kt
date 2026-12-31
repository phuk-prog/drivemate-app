package com.drivemate.app

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.view.View
import android.widget.RemoteViews
import com.drivemate.app.data.PlannedDrive
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/** A small widget for the phone's home screen: when to leave for the next planned drive, and Home, Work and Search at one tap. It asks nothing of the internet or the GPS. */
class LeaveWidget : AppWidgetProvider() {
    override fun onUpdate(context: Context, manager: AppWidgetManager, ids: IntArray) = show(context, manager, ids)

    companion object {
        /** After a plan, Home or Work has changed. */
        fun refresh(context: Context) {
            val m = AppWidgetManager.getInstance(context) ?: return
            val ids = m.getAppWidgetIds(ComponentName(context, LeaveWidget::class.java))
            if (ids.isNotEmpty()) show(context, m, ids)
        }

        /** The two lines of the widget. */
        internal fun words(next: PlannedDrive?, nowMs: Long, zone: ZoneId = ZoneId.systemDefault()): Pair<String, String> {
            if (next == null) return "Where to?" to "No drive planned"
            val at = Instant.ofEpochMilli(next.leaveMs).atZone(zone)
            val today = Instant.ofEpochMilli(nowMs).atZone(zone).toLocalDate()
            val day = when (at.toLocalDate()) { today -> ""; today.plusDays(1) -> "tomorrow, "; else -> at.format(DateTimeFormatter.ofPattern("EEEE, ", Locale.UK)) }
            return "Leave ${at.format(DateTimeFormatter.ofPattern("HH:mm"))}" to "${day}for ${next.route.to.name}".replaceFirstChar { it.uppercase() }
        }

        private fun show(context: Context, m: AppWidgetManager, ids: IntArray) {
            val app = context.applicationContext as? DriveMateApp ?: return
            val v = app.settings.values.value
            val now = System.currentTimeMillis()
            val next = app.book.all.value.planned.filter { it.leaveMs > now - 10 * 60_000L }.minByOrNull { it.leaveMs }
            val (top, under) = words(next, now)
            val views = RemoteViews(context.packageName, R.layout.widget_leave)
            views.setTextViewText(R.id.widget_top, top)
            views.setTextViewText(R.id.widget_under, under)
            fun open(code: Int, i: Intent) = PendingIntent.getActivity(context, code, i, PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
            views.setOnClickPendingIntent(R.id.widget_words, open(700, Intent(context, MainActivity::class.java).apply { next?.let { putExtra(TripAlarm.PLAN, it.id) } ?: putExtra(Shortcuts.GO, "search") }))
            for ((id, what, code) in listOf(Triple(R.id.widget_home, Shortcuts.HOME, 701), Triple(R.id.widget_work, Shortcuts.WORK, 702))) {
                views.setViewVisibility(id, if (Shortcuts.place(v, what) == null) View.GONE else View.VISIBLE)
                views.setOnClickPendingIntent(id, open(code, Shortcuts.intent(context, what)))
            }
            for (id in ids) m.updateAppWidget(id, views)
        }
    }
}
