package com.drivemate.app.data

import com.drivemate.app.engine.Navigation
import com.drivemate.app.voice.Priority
import com.drivemate.app.voice.Sound

/**
 * Every warning on a drive, the most important first. The phone's screen, the voice and the car's screen all go by this one list: what
 * can hurt somebody now, then what can cost a licence, then what is good to know. (The engine asks for its spoken warnings in the same
 * order: Navigator::update.) [said]: how it waits its turn among the other things to say; [onCar]: also a card on the car's own screen.
 */
enum class Danger(val said: Priority, val onCar: Boolean) {
    /** Along a one-way road against its traffic. */
    WrongWay(Priority.Urgent, true),
    /** A closed road close by. */
    Closed(Priority.Urgent, true),
    /** A bridge or a road that the vehicle may not fit. */
    Size(Priority.Urgent, true),
    /** A crash or a queue close by. */
    Trouble(Priority.Notice, true),
    /** A bend too tight for the speed now. */
    Bend(Priority.Urgent, true),
    /** A level crossing, a ford, a hump bridge. */
    Hazard(Priority.Notice, false),
    Camera(Priority.Urgent, true),
    LowerLimit(Priority.Notice, false),
    /** The average speed being measured. */
    Section(Priority.Notice, false),
    /** Red-light cameras, narrowed roads, schools and the like. */
    Spot(Priority.Notice, false),
    /** A crash, a queue or a closed road further on. */
    TroubleLater(Priority.Notice, true),
    Bump(Priority.Notice, false),
    /** Rumble strips, pedestrian crossings. */
    Small(Priority.Notice, false),
    MapsDiffer(Priority.Notice, false);

    /** What can hurt somebody or cost a licence now has two firm notes before its words. */
    val sound: Sound get() = if (said == Priority.Urgent) Sound.Danger else Sound.None

    companion object {
        /** What a line of the engine is about; null: no warning, or one that has no place here. */
        fun of(cue: Navigation.Cue.Alert?): Danger? = when (cue) {
            Navigation.Cue.Alert.WrongWay -> WrongWay
            Navigation.Cue.Alert.Closed -> Closed
            Navigation.Cue.Alert.Trouble -> Trouble
            Navigation.Cue.Alert.Bend -> Bend
            Navigation.Cue.Alert.Camera -> Camera
            Navigation.Cue.Alert.LowerLimit -> LowerLimit
            else -> null
        }

        fun of(kind: RoadSpot.Kind): Danger = when {
            kind.alert == Alert.Size -> Size
            kind.rank <= 3 -> Hazard
            kind == RoadSpot.Kind.Hump -> Bump
            kind.rank >= RoadSpot.LATER -> Small
            else -> Spot
        }
    }
}
