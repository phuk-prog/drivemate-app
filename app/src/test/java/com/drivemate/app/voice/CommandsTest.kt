package com.drivemate.app.voice

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class CommandsTest {
    private fun means(c: Command, vararg said: String) = said.forEach { assertEquals(it, c, Commands.parse(it)) }

    @Test fun the_ways_people_ask() {
        means(Command.GoHome, "Go home", "take me home", "navigate home please", "Drive home")
        means(Command.GoToWork, "take me to work", "go to work")
        means(Command.FindFuel, "find petrol", "Where's the nearest petrol station?", "I need diesel", "petrol")
        means(Command.FindParking, "find parking", "find a car park", "I need somewhere to park")
        means(Command.FindCharging, "find a charger", "where can I charge")
        means(Command.AvoidAhead(503.0), "avoid the road ahead", "The road is blocked", "road closed", "road's closed".replace("'s", " is"))
        means(Command.AvoidAhead(805.0), "the road is blocked for half a mile")
        means(Command.AvoidAhead(1609.0), "avoid this road for a mile")
        means(Command.Pothole, "report pothole", "there's a pot hole here")
        means(Command.Repeat, "repeat instruction", "say that again", "what was that?")
        means(Command.Mute, "mute voice", "be quiet")
        means(Command.Unmute, "unmute", "voice on")
        means(Command.HowLong, "how long left", "How long have I got left?", "what time will we get there", "how far is it")
        means(Command.EndDrive, "end navigation", "stop the route", "cancel navigation")
        means(Command.Yes, "yes", "OK"); means(Command.No, "no")
    }

    @Test fun when_it_is_not_clear_nothing_is_done() {
        for (s in listOf("", "the weather is nice", "home", "stop", "I left it at home", "don't end navigation", "do not go home",
            "find petrol and then parking", "end", "is the road closed", "never mind")) assertNull("\"$s\" gave ${Commands.parse(s)}", Commands.parse(s))
    }
}
