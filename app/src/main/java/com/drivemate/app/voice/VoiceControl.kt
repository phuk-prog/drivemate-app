package com.drivemate.app.voice

import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Engine
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.ui.arrivalText
import com.drivemate.app.ui.durationText
import com.drivemate.app.ui.turnDistanceText
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * What the driver says on a drive, done. What would change the journey is asked first ("Shall I end the drive?") and only a clear yes
 * does it; small things are done at once. When it is not clear, nothing is done and that is said.
 */
class VoiceControl(private val app: DriveMateApp, private val scope: CoroutineScope) {
    /** For the screen to do: leave the drive for somewhere else, or end it. */
    sealed interface Ask {
        data class GoTo(val place: SavedPlace) : Ask
        data object End : Ask
    }

    val asks = MutableSharedFlow<Ask>(extraBufferCapacity = 1)
    val listener = Listener(app) { heard(it) }
    private var pending: (suspend () -> Unit)? = null
    private var pendingUntil = 0L

    /** The microphone was tapped. Our own voice stops first. */
    fun tap() {
        app.voice.cancel()
        listener.listen()
    }

    internal fun heard(said: List<String>) {
        // The recogniser's guesses must agree about what is asked for.
        val c = said.mapNotNull(Commands::parse).distinct().singleOrNull()
        val yes = pending.takeIf { android.os.SystemClock.elapsedRealtime() < pendingUntil }
        pending = null
        if (yes != null && c == Command.Yes) { scope.launch { yes() }; return }
        if (yes != null && (c == null || c == Command.No)) return say("OK, as it is")
        when (c) {
            null, Command.Yes, Command.No -> say("Sorry, I did not get that")
            Command.Repeat -> app.voice.again()
            Command.Mute -> app.settings.update { it.copy(voice = false) }
            Command.Unmute -> { app.settings.update { it.copy(voice = true) }; say("Directions on") }
            Command.Pothole -> say(app.markHere("Pothole").substringBefore("."))
            Command.Mark -> say(app.markHere("Marked on a drive").substringBefore("."))
            Command.HowLong -> say(howLong())
            is Command.AvoidAhead -> scope.launch { app.blockAhead(c.metres) } // says what came of it
            Command.EndDrive -> ask("Shall I end the drive?") { asks.emit(Ask.End) }
            Command.GoHome -> go("home", app.settings.values.value.home)
            Command.GoToWork -> go("to work", app.settings.values.value.work)
            Command.FindFuel -> find(NearbyKind.Fuel, "petrol")
            Command.FindParking -> find(NearbyKind.Parking, "parking")
            Command.FindCharging -> find(NearbyKind.Charging, "charging")
        }
    }

    private fun say(text: String) = app.voice.say(text, always = true)

    private fun ask(question: String, yes: suspend () -> Unit) {
        pending = yes
        pendingUntil = android.os.SystemClock.elapsedRealtime() + 20_000
        app.voice.say(question, always = true) { listener.listen() }
    }

    private fun go(where: String, p: SavedPlace?) {
        if (p == null) return say("That place is not set yet")
        ask("Shall I take you $where instead?") { asks.emit(Ask.GoTo(p)) }
    }

    private fun howLong(): String {
        val u = app.routing.drive.value?.ui?.value ?: return "Not driving"
        val s = u.state ?: return "Waiting for your position"
        val secs = s.remainingS + (u.trafficDelayS ?: 0.0)
        return "${spokenTime(secs)}, arriving at ${arrivalText(secs)}"
    }

    /** The nearest one that is not behind the car's back is put forward as a stop. */
    private fun find(kind: NearbyKind, what: String) {
        val d = app.routing.drive.value ?: return
        val s = d.ui.value.state ?: return say("Waiting for your position")
        scope.launch {
            val found = withContext(Dispatchers.IO) { runCatching { app.routing.nearby(kind.offlineKinds, s.snappedLat, s.snappedLon) }.getOrDefault(emptyList()) }
            val route = d.routePoints()
            // Of the nearest few: the one that is closest to the way still to drive.
            val best = found.take(12).minByOrNull { p -> p.distanceM + 2 * offRoute(route, s.alongM, p.lat, p.lon) }
                ?: return@launch say("No $what found near here")
            ask("${best.name.ifBlank { what }}, ${spokenDistance(best.distanceM)} from here. Shall I stop there?") {
                val error = app.routing.drive.value?.addStop(SavedPlace(best.name, best.area, best.lat, best.lon))
                say(if (error == null) "Added" else "There is no way there")
            }
        }
    }

    fun close() = listener.stop()

    companion object {
        internal fun offRoute(route: DoubleArray, alongM: Double, lat: Double, lon: Double, aheadM: Double = 15_000.0): Double {
            var at = 0.0
            var least = Double.MAX_VALUE
            for (i in 1 until route.size / 2) {
                at += Engine.distanceM(route[2 * i - 2], route[2 * i - 1], route[2 * i], route[2 * i + 1])
                if (at < alongM) continue
                if (at > alongM + aheadM) break
                least = minOf(least, Engine.distanceM(route[2 * i], route[2 * i + 1], lat, lon))
            }
            return least.coerceAtMost(20_000.0)
        }

        internal fun spokenTime(seconds: Double): String {
            val m = (seconds / 60).toInt().coerceAtLeast(1)
            val h = m / 60
            fun n(x: Int, w: String) = "$x $w${if (x == 1) "" else "s"}"
            return if (h == 0) n(m, "minute") else if (m % 60 == 0) n(h, "hour") else "${n(h, "hour")} and ${n(m % 60, "minute")}"
        }

        internal fun spokenDistance(metres: Double): String = turnDistanceText(metres).replace(" mi", " miles").replace(" yds", " yards").let { if (it == "1 miles") "1 mile" else it }
    }
}
