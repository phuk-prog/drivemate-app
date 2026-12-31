package com.drivemate.app

import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.drawable.Icon
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings

/** What a long press on the app's icon offers: Home, Work and the car, as far as they are set. Each shows the way there; nothing starts by itself. */
object Shortcuts {
    const val GO = "go"
    const val HOME = "home"
    const val WORK = "work"
    const val CAR = "car"

    fun intent(context: Context, what: String): Intent =
        Intent(context, MainActivity::class.java).setAction(Intent.ACTION_VIEW).putExtra(GO, what).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)

    fun place(v: Settings.Values, what: String?): SavedPlace? = when (what) {
        HOME -> v.home
        WORK -> v.work
        CAR -> v.parked?.copy(name = "Your car")
        else -> null
    }

    fun update(context: Context, v: Settings.Values) {
        val m = context.getSystemService(ShortcutManager::class.java) ?: return
        val all = listOf(Triple(HOME, "Home", R.drawable.ic_go_home), Triple(WORK, "Work", R.drawable.ic_go_work), Triple(CAR, "My car", R.drawable.ic_go_car))
            .filter { place(v, it.first) != null }
        runCatching {
            m.dynamicShortcuts = all.mapIndexed { i, (what, label, icon) ->
                ShortcutInfo.Builder(context, what).setShortLabel(label).setLongLabel(if (what == CAR) "Way back to my car" else "Drive to $label")
                    .setIcon(Icon.createWithResource(context, icon)).setIntent(intent(context, what)).setRank(i).build()
            }
        }
    }
}
