package com.drivemate.app.routing

import com.drivemate.app.engine.FreeDrive
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.voice.Priority
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Driving with no destination: feeds positions to the engine, says what it has to say, and chimes once when over a limit that is known. */
class FreeDriveController(private val engine: FreeDrive, private val voice: Voice) {
    data class Ui(
        val state: FreeDrive.State = FreeDrive.State(), val speedMph: Int = 0, val overLimit: Boolean = false,
        val track: GpsFilter.Track = GpsFilter.Track.Acquiring, val gpsOff: Boolean = false, val gpsDenied: Boolean = false, val drivenM: Double = 0.0,
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()
    private var last: GpsFilter.Estimate? = null
    private var overSince = -1.0
    private val spotVoice = com.drivemate.app.data.SpotVoice()

    fun onEstimate(e: GpsFilter.Estimate) {
        if (e.tSeconds == last?.tSeconds) return // the same place once more: it was the satellites' count that changed
        val s = engine.update(e, voice.leadS, voice.cameras)
        val was = _ui.value
        val mph = (e.speedMps * 2.236936).toInt()
        val above = s.limitMph > 0 && mph > voice.speedWarning.allowed(s.limitMph) && e.track == GpsFilter.Track.Tracked
        overSince = if (!above) -1.0 else if (overSince < 0) e.tSeconds else overSince
        val over = above && (was.overLimit || e.tSeconds - overSince >= 2.0)
        if (over && !was.overLimit) voice.chime()
        for (line in s.say) voice.say(line, priority = Priority.Urgent)
        if (s.say.isEmpty() && s.sure) spotVoice.next(s.spots, e.speedMps, voice.quiet)?.let { voice.say(it.say.orEmpty(), priority = com.drivemate.app.data.Danger.of(it).said) }
        val l = last
        val moved = if (l != null && !e.coasting && !l.coasting && e.speedMps > 1.5) com.drivemate.app.engine.Engine.distanceM(l.lat, l.lon, e.lat, e.lon) else 0.0
        last = e
        _ui.value = was.copy(state = s, speedMph = mph, overLimit = over, track = e.track, drivenM = was.drivenM + moved)
    }

    fun gpsStatus(on: Boolean, permitted: Boolean) { _ui.value = _ui.value.copy(gpsOff = !on, gpsDenied = !permitted) }

    fun close() {
        voice.cancel()
        engine.close()
    }
}
