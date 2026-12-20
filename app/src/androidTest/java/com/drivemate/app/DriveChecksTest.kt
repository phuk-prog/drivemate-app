package com.drivemate.app

import androidx.car.app.navigation.model.Step
import com.drivemate.app.car.CarIcons
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Navigation
import com.drivemate.app.online.TomTom
import org.json.JSONObject
import org.junit.Test

class DriveChecksTest {
    private val state = Navigation.State(
        active = true, stepIndex = 1, toStepM = 1609.344, thenIndex = -1, roundaboutExitsPassed = 0,
        speedLimitMph = 70, remainingM = 12000.0, remainingS = 600.0, offRoute = false, rerouted = false,
        arrived = false, roadName = "", roadRef = "M61", roadRefStyle = Navigation.RefStyle.Motorway,
        say = emptyList(), snappedLat = 53.0, snappedLon = -2.0, alongM = 50.0, onRoute = true,
    )

    @Test fun approachBoundariesAndYards() {
        check(!state.copy(toStepM = 18 * 1609.344).showLanes(false))
        check(state.showLanes(false) && !state.showLanes(true))
        check(!state.copy(offRoute = true).showLanes(false))
        check(!state.copy(toStepM = 0.0).showLanes(false))
        val rural = state.copy(roadRefStyle = Navigation.RefStyle.Other, speedLimitMph = 50)
        check(!rural.copy(toStepM = 805.0).showLanes(false))
        check(rural.copy(toStepM = 804.672).showLanes(false))
        check(!rural.copy(speedLimitMph = 30, toStepM = 275.0).showLanes(false))
        check(rural.copy(speedLimitMph = 30, toStepM = 274.32).showLanes(false))
        check(Engine.displayDistance(804.672).value == "880")
        check(Engine.displayDistance(1609.343).unit == "yds")
        check(Engine.displayDistance(1609.344).unit == "mi")
    }

    @Test fun carHasLaneDirectionsAndImage() {
        val step = Navigation.Step(Navigation.Maneuver.Continue, 0, "M61", "M61",
            Navigation.RefStyle.Motorway, "", "Stay on the M61",
            listOf("slight_left", "through", "through;right"), listOf(false, true, true), 0.0, 800.0)
        val builder = Step.Builder(step.text)
        CarIcons.addLanes(builder, step)
        val car = builder.build()
        check(car.lanesImage != null && car.lanes.size == 3)
        check(car.lanes[1].directions.single().isRecommended)
        check(car.lanes[2].directions.count { it.isRecommended } == 1)
        check(car.lanes[0].directions.none { it.isRecommended })
    }

    @Test fun trafficDelayIsNeverInvented() {
        val response = JSONObject("""{"routes":[{"summary":{"travelTimeInSeconds":230,"trafficDelayInSeconds":30},
            "legs":[{"points":[{"latitude":53,"longitude":-2},{"latitude":53.1,"longitude":-2}]}],
            "sections":[{"sectionType":"TRAFFIC","startPointIndex":0,"endPointIndex":1,"magnitudeOfDelay":3}]}]}""")
        val client = TomTom("")
        val result = client.parseTraffic(response)
        check(result.delayS == 30.0 && result.levels.single() == 2)
        response.getJSONArray("routes").getJSONObject(0).getJSONObject("summary").remove("trafficDelayInSeconds")
        check(runCatching { client.parseTraffic(response) }.isFailure)
    }
}
