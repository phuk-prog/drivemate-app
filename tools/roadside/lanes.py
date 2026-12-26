#!/usr/bin/env python3
"""lanes.py UK.osm.pbf OUT.tsv: turn lanes the road details file cannot give, from OpenStreetMap.

Two-way roads: that file has their arrows but not which way the road was drawn, so it cannot say which face the driver.
With the end nodes the engine can: "forward" lanes lead to the last node, "backward" lanes to the first.
Roads with a lane that is not for cars: a bus lane is written as "bus" in place of its arrow, so it is never one to use;
a cycle lane is left out. A bus lane with hours counts as one all day: the app cannot know when it may be used.
Needs pyosmium. Lines out:
  L  way  first_node  last_node  forward  backward      two-way ("-" when that way has none)
  O  way  lanes                                         one-way, only where it differs from turn:lanes
  D  way  count  after after...                         fast one-way roads without arrows but with signs over the lanes: after
                                                        which lanes the signs part (no place is over lanes of both sides)
"""
import sys

import osmium


def cars_only(tags, side):
    """turn:lanes for a car: `side` is "", ":forward" or ":backward"."""
    paint = tags.get("turn:lanes" + side)
    if not paint:
        # No arrows. The lanes still count if one of them is for buses: the app must not say to use that one.
        bans = next((tags.get(f"{k}:lanes{side}") for k in ("motorcar", "motor_vehicle", "vehicle", "access", "bus", "psv") if tags.get(f"{k}:lanes{side}")), "")
        if "|" not in bans:
            return None
        paint = "|" * bans.count("|")
        found = cars_only({**tags, "turn:lanes" + side: paint}, side)
        return found if "bus" in found.split("|") else None
    lanes = paint.split("|")

    def who(key):
        v = tags.get(f"{key}:lanes{side}")
        v = v.split("|") if v else []
        return v if len(v) == len(lanes) else [""] * len(lanes)

    # The most exact rule for a car wins.
    car = [a or b or c or d for a, b, c, d in zip(who("motorcar"), who("motor_vehicle"), who("vehicle"), who("access"))]
    bus = [a or b for a, b in zip(who("bus"), who("psv"))]
    bike = who("bicycle")
    out = []
    for arrow, c, b, k in zip(lanes, car, bus, bike):
        shut = c in ("no", "private") or (not c and (b == "designated" or k == "designated"))
        if not shut:
            out.append(arrow)
        elif b in ("designated", "yes"):
            out.append("bus")
        # else a cycle lane, or a strip nobody drives in
    return "|".join(out)


def signs_part(tags):
    """(number of lanes, [after which lanes the signs part]) from destination:lanes, or None."""
    lanes = []
    for key in ("destination:lanes", "destination:ref:lanes"):
        told = tags.get(key, "").split("|")
        if len(told) < 2:
            continue
        lanes = lanes or [set() for _ in told]
        if len(told) != len(lanes):
            return None
        for lane, places in zip(lanes, told):
            lane.update((key, p.strip()) for p in places.split(";") if p.strip() not in ("", "none"))
    if not lanes or tags.get("lanes") != str(len(lanes)) or not all(lanes):
        return None
    return len(lanes), [k for k in range(1, len(lanes)) if not set.union(*lanes[:k]) & set.union(*lanes[k:])]


def main(src, out):
    two = one = signs = 0
    f = osmium.FileProcessor(src, osmium.osm.WAY).with_filter(osmium.filter.KeyFilter(
        "turn:lanes", "turn:lanes:forward", "turn:lanes:backward", "destination:lanes", *(f"{k}:lanes" for k in ("motorcar", "motor_vehicle", "vehicle", "access", "bus", "psv"))))
    with open(out, "w") as o:
        o.write("# Turn lanes, (c) OpenStreetMap contributors, ODbL 1.0. Built by tools/roadside/lanes.py.\n")
        for w in f:
            if "highway" not in w.tags or w.tags.get("oneway") == "-1" or len(w.nodes) < 2:
                continue
            if w.tags.get("oneway") in ("yes", "1") or (w.tags["highway"] in ("motorway", "motorway_link") and w.tags.get("oneway") != "no") \
                    or w.tags.get("junction") in ("roundabout", "circular"):
                side = "" if w.tags.get("turn:lanes") or not w.tags.get("turn:lanes:forward") else ":forward"
                paint = cars_only(dict(w.tags), side)
                if paint is not None and paint != w.tags.get("turn:lanes" + side):
                    o.write(f"O\t{w.id}\t{paint or '-'}\n")
                    one += 1
                part = signs_part(dict(w.tags)) if w.tags["highway"] in ("motorway", "trunk") and not w.tags.get("turn:lanes") else None
                if part:
                    o.write(f"D\t{w.id}\t{part[0]}\t{' '.join(map(str, part[1]))}\n")
                    signs += 1
                continue
            clean = [(cars_only(dict(w.tags), s) or "-").replace("\t", " ") for s in (":forward", ":backward")]
            if "turn:lanes:forward" not in w.tags and "turn:lanes:backward" not in w.tags:
                continue
            o.write(f"L\t{w.id}\t{w.nodes[0].ref}\t{w.nodes[-1].ref}\t{clean[0]}\t{clean[1]}\n")
            two += 1
    print(two, "two-way roads with turn lanes,", one, "one-way roads with a lane not for cars,", signs, "with signs over the lanes")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
