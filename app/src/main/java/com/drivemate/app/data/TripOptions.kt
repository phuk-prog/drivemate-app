package com.drivemate.app.data

import org.json.JSONObject

/** What the driver chose in the route preview for one trip. Settings stay as they are, and hold again for the next one. */
data class TripOptions(
    val avoidMotorways: Boolean, val avoidTolls: Boolean, val avoidFerries: Boolean, val avoidUnpaved: Boolean, val avoidZones: Boolean, val goal: RouteGoal,
    val avoidHard: Boolean = false,
) {
    /** [v] as it holds on this trip. */
    fun on(v: Settings.Values): Settings.Values = v.copy(avoidMotorways = avoidMotorways, avoidTolls = avoidTolls, avoidFerries = avoidFerries, avoidUnpaved = avoidUnpaved,
        goal = goal, avoidHard = avoidHard, vehicle = v.vehicle.copy(avoidZones = avoidZones))

    fun toJson(): JSONObject = JSONObject().put("motorways", avoidMotorways).put("tolls", avoidTolls).put("ferries", avoidFerries).put("unpaved", avoidUnpaved).put("zones", avoidZones).put("goal", goal.name).put("hard", avoidHard)

    companion object {
        fun of(v: Settings.Values) = TripOptions(v.avoidMotorways, v.avoidTolls, v.avoidFerries, v.avoidUnpaved, v.vehicle.avoidZones, v.goal, v.avoidHard)

        fun fromJson(o: JSONObject) = TripOptions(o.getBoolean("motorways"), o.getBoolean("tolls"), o.getBoolean("ferries"), o.getBoolean("unpaved"), o.getBoolean("zones"), RouteGoal.valueOf(o.getString("goal")), o.optBoolean("hard"))
    }
}
