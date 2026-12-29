package com.drivemate.app.data

import org.json.JSONObject

/**
 * Settings, places, saved routes and planned drives in one file, to take to another phone. The keys for online services are never in it:
 * Android seals them to this phone. The file does hold Home, Work and the other places, so it is for the driver alone.
 */
object Backup {
    private const val KIND = "drivemate-backup"
    const val NAME = "DriveMate-backup.json"

    fun write(settings: Settings, book: TripBook): String =
        JSONObject().put("kind", KIND).put("version", 1).put("madeMs", System.currentTimeMillis()).put("settings", settings.backup()).put("trips", book.backup()).toString(1)

    /** What came of it, in words. Nothing changes when the file is not one of ours or is damaged. */
    fun read(text: String, settings: Settings, book: TripBook): String {
        val o = runCatching { JSONObject(text) }.getOrNull()?.takeIf { it.optString("kind") == KIND } ?: return "That is not a DriveMate backup"
        val s = o.optJSONObject("settings") ?: return "That backup is damaged"
        if (!settings.restore(s)) return "That backup is damaged. Nothing was changed"
        o.optJSONObject("trips")?.let(book::restore)
        return "Your settings and places are back. Put your online keys in again, if you use any"
    }
}
