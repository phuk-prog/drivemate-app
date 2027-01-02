#!/usr/bin/env python3
"""extract.py MAP.osm.pbf PLACES.tsv ADDRESSES.tsv

Reads the raw OpenStreetMap file and writes what the offline search is built from (engine/tools/search_build.cpp):

  PLACES.tsv     named places to go: name, what it is, importance (0-255), lat, lon
  ADDRESSES.tsv  what has a house number, or a postcode of Northern Ireland or the islands: number, street, town, postcode, lat, lon (as on the map)

The detailed map tiles were read before, but they leave out what the map does not draw: petrol stations, car parks,
parks and most attractions were not in them at all.

Quicker with a file that holds only what is needed (see .github/workflows/search-data.yml for the osmium command).
Needs pyosmium 4. Map data (c) OpenStreetMap contributors, ODbL.
"""
import collections
import math
import re
import sys
import unicodedata

import osmium

# (tag, value or None for any, label or None for the value itself, importance): the first that fits is what it is.
# Importance is how much people drive to it. The app's Nearby screen finds places by these labels (Online.kt).
RULES = [
    ("historic", "castle", "Castle", 200), ("tourism", "attraction", "Attraction", 190),
    ("tourism", "museum", "Museum", 180), ("tourism", "theme_park", "Theme park", 190),
    ("tourism", "zoo", "Zoo", 190), ("amenity", "hospital", "Hospital", 200),
    ("amenity", "university", "University", 170), ("amenity", "college", "College", 130),
    ("amenity", "school", "School", 120), ("amenity", "fuel", "Petrol station", 150),
    ("amenity", "toilets", "Toilets", 90), ("amenity", "atm", "Cash machine", 70),
    ("amenity", "charging_station", "EV charging", 130), ("amenity", "parking", "Car park", 110),
    ("amenity", "pub", "Pub", 110), ("amenity", "restaurant", "Restaurant", 100),
    ("amenity", "cafe", "Café", 90), ("amenity", "fast_food", "Fast food", 90),
    ("amenity", "cinema", "Cinema", 140), ("amenity", "theatre", "Theatre", 140),
    ("amenity", "library", "Library", 110), ("amenity", "pharmacy", "Pharmacy", 110),
    ("amenity", "doctors", "Doctors", 120), ("amenity", "dentist", "Dentist", 100),
    ("amenity", "police", "Police", 130), ("amenity", "townhall", "Town hall", 130),
    ("amenity", "place_of_worship", "Church", 90), ("amenity", "ferry_terminal", "Ferry terminal", 170),
    ("leisure", "sports_centre", "Sports centre", 120), ("leisure", "stadium", "Stadium", 170),
    ("leisure", "park", "Park", 120), ("leisure", "golf_course", "Golf course", 120),
    ("tourism", "hotel", "Hotel", 130), ("tourism", "guest_house", "Guest house", 90),
    ("tourism", "camp_site", "Campsite", 110), ("tourism", "caravan_site", "Caravan site", 110),
    ("shop", "supermarket", "Supermarket", 160), ("shop", "mall", "Shopping centre", 160),
    ("shop", "department_store", "Department store", 140), ("shop", "car_repair", "Garage", 100),
    ("shop", "yes", "Shop", 80), ("shop", None, None, 80), ("amenity", None, None, 70),
    ("tourism", None, None, 90), ("historic", None, None, 80), ("leisure", None, None, 70),
]
# Street furniture, and things within a place rather than a place to drive to. The first two lines were always left
# out; the rest never reached the map tiles.
NOT_PLACES = set("""yes vending_machine bench waste_basket bicycle_parking post_box telephone recycling artwork
information memorial pitch playground picnic_site
no vacant disused closed abandoned parking_space parking_entrance motorcycle_parking grit_bin clock public_bookcase
water_point watering_place bbq waste_disposal letter_box smoking_area trolley_bay loading_dock lounger hunting_stand
give_box feeding_place compressed_air device_charging_station payment_terminal ticket_validator waste_transfer_station
picnic_table bleachers outdoor_seating track fitness_station firepit schoolyard camp_pitch
boundary_stone milestone mine_shaft roman_road canal canal_lock railway railway_station road wreck blue_plaque plaque
tank_trap anti-tank_block charcoal_pile hut_circle cannon""".split())
# No use to a stranger when the map says it is private.
PUBLIC_ONLY = {"Toilets", "Petrol station", "EV charging", "Car park", "Garden", "Swimming pool", "Fishing", "Slipway"}
# Called by the firm when it has no name of its own.
FIRMS = {"Petrol station", "EV charging", "Supermarket"}
# Wanted by drivers whatever they are called: one in fifteen petrol stations and two in five chargers have no name on the map.
NEEDED = {"Petrol station", "EV charging", "Toilets", "Cash machine", "Recycling centre", "Car park"}
# Large grounds: mapped once as a point and again as an area, or in parts, some way apart.
GROUNDS = {"Hospital", "University", "College", "School", "Park", "Golf course", "Castle", "Attraction", "Theme park",
           "Zoo", "Stadium", "Campsite", "Caravan site", "Nature reserve", "Shopping centre", "Services", "Airport",
           "Garden", "Common", "Marina", "Archaeological site"}


def what_is(t):
    """(label, importance) of a mapped thing, or None when it is not a place to go."""
    if t.get("disused") == "yes" or t.get("abandoned") == "yes":
        return None
    road = t.get("highway")
    if road in ("services", "rest_area"):
        return "Services", 160
    if road and road != "pedestrian":   # a street that is also, say, a Roman road: found as a street
        return None
    if t.get("railway") in ("station", "halt"):
        small = t.get("station") == "miniature" or t.get("railway:miniature") or t.get("miniature") == "yes"
        return None if small else ("Station", 180)
    if t.get("aeroway") == "aerodrome" and t.get("iata"):
        return "Airport", 200
    if t.get("amenity") == "recycling" and t.get("recycling_type") == "centre":
        return None if t.get("access") in ("private", "no") else ("Recycling centre", 110)
    for key, value, label, importance in RULES:
        v = t.get(key)
        if not v or (value and v != value) or (not value and v in NOT_PLACES):
            continue
        label = label or (v[0].upper() + v[1:]).replace("_", " ").split(";")[0]
        if label in PUBLIC_ONLY and t.get("access") in ("private", "no"):
            return None
        return label, importance
    return None


def items(t):
    return [(x.k, x.v) for x in t] if not isinstance(t, dict) else list(t.items())


def names(t, label):
    """What it is called: the English name first, and the name on the ground when that is another one."""
    own = t.get("name")
    out = [t.get("name:en") or own or ((t.get("brand") or t.get("operator") or t.get("network")) if label in FIRMS else None)]
    if not out[0]:
        # For boats, or a tank in a yard: not for a car.
        boats = t.get("boat") == "yes" or t.get("motorcar") == "no" or any(k.startswith("seamark") for k, _ in items(t))
        # Most car parks with no name belong to a shop or an office: only those that the map says are for everybody, and not at the kerb.
        open_to_all = t.get("access") in ("yes", "public", "permissive") or t.get("fee") == "yes" or t.get("park_ride") not in (None, "no")
        other = boats or (label == "Car park" and (not open_to_all or t.get("parking") in ("street_side", "lane", "on_kerb", "half_on_kerb", "layby")))
        other = other or (label == "Toilets" and t.get("access") == "customers")
        return [label] if label in NEEDED and not other else []
    if own and fold(own) != fold(out[0]) and label not in PUBLIC_ONLY:
        out.append(own)
    return [re.sub(r"\s+", " ", n).strip() for n in out]


def fold(s):
    s = "".join(c for c in unicodedata.normalize("NFD", s.lower()) if not unicodedata.combining(c))
    return re.sub(r"[^\w]", "", s.replace("saint", "st")) or s


def middle(ring):
    """(lat, lon, size in square metres) of an area: its centre of gravity, or when that is outside (a curved park),
    the middle of the widest part level with it, so that the place is always in its own grounds."""
    lat0, lon0 = ring[0]
    k = 111195 * math.cos(math.radians(lat0))
    p = [((lon - lon0) * k, (lat - lat0) * 111195) for lat, lon in ring]
    if p[0] != p[-1]:
        p.append(p[0])
    a = cx = cy = 0.0
    for (x0, y0), (x1, y1) in zip(p, p[1:]):
        c = x0 * y1 - x1 * y0
        a, cx, cy = a + c, cx + (x0 + x1) * c, cy + (y0 + y1) * c
    if abs(a) < 1:   # a line, or next to nothing
        cx, cy = sum(x for x, _ in p[:-1] or p) / max(1, len(p) - 1), sum(y for _, y in p[:-1] or p) / max(1, len(p) - 1)
    else:
        cx, cy = cx / (3 * a), cy / (3 * a)
        cross = sorted(x0 + (cy - y0) * (x1 - x0) / (y1 - y0) for (x0, y0), (x1, y1) in zip(p, p[1:]) if (y0 > cy) != (y1 > cy))
        spans = list(zip(cross[::2], cross[1::2]))
        if spans and not any(l <= cx <= r for l, r in spans):
            l, r = max(spans, key=lambda s: s[1] - s[0])
            cx = (l + r) / 2
    return lat0 + cy / 111195, lon0 + cx / k, abs(a) / 2


def rings(ways):
    """Joins the ways round the outside of an area end to end: [[(id, lat, lon) ...] ...] -> closed rings."""
    left, out = [w for w in ways if len(w) > 1], []
    while left:
        ring = left.pop()
        while ring[0][0] != ring[-1][0]:
            for i, w in enumerate(left):
                if ring[-1][0] in (w[0][0], w[-1][0]):
                    ring = ring + (w if w[0][0] == ring[-1][0] else w[::-1])[1:]
                    del left[i]
                    break
            else:
                break   # not closed: the map is missing a piece
        out.append(ring)
    return out


def metres(a, b):
    return math.hypot(a[0] - b[0], (a[1] - b[1]) * math.cos(math.radians(a[0]))) * 111195


def once(places):
    """The same place mapped twice (a point and a building, or a school in two parts) is one place. Two branches of a
    chain in one street are two."""
    places.sort(key=lambda p: -p[5])   # the largest area stands for it
    cells, out = collections.defaultdict(list), []
    for p in places:
        name, label, _, lat, lon, size = p
        far = 400 if label in GROUNDS else 80
        cy, cx = int(lat / 0.004), int(lon / 0.007)
        key = fold(name), label
        same = [q for dy in (-1, 0, 1) for dx in (-1, 0, 1) for q in cells.get((key, cy + dy, cx + dx), ())]
        if any(metres((lat, lon), q[3:5]) < (far if label in GROUNDS or bool(q[5]) != bool(size) else 20) for q in same):
            continue
        cells[key, cy, cx].append(p)
        out.append(p)
    return out


def main():
    source, places_to, addresses_to = sys.argv[1:4]

    def wanted(t):
        return what_is(t) is not None or "addr:housenumber" in t or "addr:postcode" in t

    # Areas made of several ways (large schools, hospitals, parks): which ways, so that they can be kept on the way past.
    relations, parts = [], {}
    for r in osmium.FileProcessor(source, osmium.osm.RELATION):
        if r.tags.get("type") in ("multipolygon", "boundary", "site") and wanted(r.tags):
            ways = [m.ref for m in r.members if m.type == "w" and m.role != "inner"]
            relations.append((dict(r.tags), ways))
            parts.update(dict.fromkeys(ways))

    places, counts = [], collections.Counter()
    with open(addresses_to, "w", encoding="utf-8") as addresses:
        def take(t, lat, lon, size):
            kind = what_is(t)
            if kind:
                for name in names(t, kind[0]):
                    places.append((name, kind[0], kind[1], lat, lon, size))
            number, postcode = t.get("addr:housenumber", ""), t.get("addr:postcode", "")
            if not number and not postcode.upper().startswith(("BT", "IM", "JE", "GY")):
                postcode = ""   # Great Britain's come from OS Code-Point Open
            # A line of houses with only its ends numbered says nothing about where the others are.
            if (number or postcode) and "addr:interpolation" not in t:
                town = t.get("addr:city") or t.get("addr:town") or t.get("addr:village") or ""
                row = (number, t.get("addr:street") or t.get("addr:place") or "", town, postcode)
                addresses.write("\t".join(re.sub(r"\s+", " ", v).strip() for v in row) + f"\t{lat:.6f}\t{lon:.6f}\n")
                counts["addresses"] += 1

        tagged = osmium.filter.EmptyTagFilter().enable_for(osmium.osm.NODE)
        objects = osmium.FileProcessor(source, osmium.osm.NODE | osmium.osm.WAY).with_locations().with_filter(tagged)
        for o in objects:
            if o.is_node():
                if wanted(o.tags):
                    take(o.tags, o.location.lat, o.location.lon, 0)
                continue
            part = o.id in parts
            use = bool(len(o.tags)) and wanted(o.tags)
            if not part and not use:
                continue
            line = [(n.ref, n.lat, n.lon) for n in o.nodes if n.location.valid()]   # cut off at the file's edge
            if not line:
                continue
            if part:
                parts[o.id] = line
            if use:
                take(o.tags, *middle([p[1:] for p in line]))
        for t, ways in relations:
            shapes = [middle([p[1:] for p in ring]) for ring in rings([parts[w] for w in ways if parts[w]])]
            if shapes:
                take(t, *max(shapes, key=lambda s: s[2]))

    kept = once(places)
    with open(places_to, "w", encoding="utf-8") as f:
        for name, label, importance, lat, lon, _ in sorted(kept):
            f.write(f"{name}\t{label}\t{importance}\t{lat:.6f}\t{lon:.6f}\n")
    print(f"places {len(kept)} ({len(places) - len(kept)} mapped twice), addresses {counts['addresses']}", file=sys.stderr)


if __name__ == "__main__":
    main()
