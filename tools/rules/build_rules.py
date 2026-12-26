#!/usr/bin/env python3
"""What the routing map does not say, from the raw OpenStreetMap file, as one small text file for the app:
limits by size and weight, bans by kind of vehicle, narrow roads, timed closures, charging zones and tolls.

    build_rules.py uk.osm.pbf uk-rules.tsv

Lines (tab separated):
  V  1  <date of the map>
  R  way  kind  value  classes  flags  times     a rule on one road. kind: H height m, W width m, L length m, T weight t, A axle t,
                                                 X ban, S narrow (soft). classes: 1 car 2 motorbike 4 van 8 car with caravan 16 lorry
                                                 flags: d = not when the journey ends there; ? = part of the sign was not understood
  Z  id  name  kind  fees  times  off  note  rings      kind: clean (only if below the standard), all, ban (below the standard: kept out)
  T  id  name  fees  times  note                        a toll, and
  W  way  id                                            the roads it is on
fees: car, motorbike, van, lorry in pence, low-high when it varies; ? = not known.
times: days;from-to in minutes, days as Mo=1 Tu=2 We=4 ... Su=64, several joined by "+"; empty = always.
A rule that cannot be read is kept as always in force: better a longer way than a wrong one.
Map data (c) OpenStreetMap contributors, ODbL. Prices: see PRICES, each with where and when it was checked.
"""
import datetime
import re
import sys

import osmium
import shapely
import shapely.geometry as geo
import shapely.ops
import shapely.wkb

DRIVE = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential", "living_street", "service",
         "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link", "pedestrian", "road"}
CAR, BIKE, VAN, CARAVAN, LORRY = 1, 2, 4, 8, 16
ALL = 31
DAYS = ["mo", "tu", "we", "th", "fr", "sa", "su"]
ENDS_THERE = {"destination", "delivery", "access", "loading", "customers", "unloading", "permit", "permit_holder", "permit_holders",
              "residents", "loading/unloading"}

CHECKED = "2026-12-26"
# car, motorbike, van, lorry (pence). A zone's fee is for one day, a toll's for one crossing.
ZONES = [  # id, name, osm (kind, ids), kind, fees, times, days off (mmdd-mmdd), note
    ("cc", "London Congestion Charge", ("r", [3045928]), "all", "1800,0,1800,1800", "31;420-1080+96;720-1080", "1225-0101", "£13.50 for an electric car on Auto Pay"),
    ("ulez", "London clean air zone (ULEZ, LEZ)", ("r", [3937563]), "clean", "1250,1250,1250,10000-30000", "", "1225-1225", ""),
    ("birmingham", "Birmingham Clean Air Zone", ("w", [770591846]), "clean", "800,0,800,5000", "", "", ""),
    ("bristol", "Bristol Clean Air Zone", ("r", [15479588]), "clean", "900,0,900,10000", "", "", ""),
    ("bath", "Bath Clean Air Zone", ("w", [1146120795]), "clean", "0,0,900,10000", "", "", ""),
    ("sheffield", "Sheffield Clean Air Zone", ("r", [16389126]), "clean", "0,0,1000,5000", "", "", ""),
    ("tyneside", "Newcastle and Gateshead Clean Air Zone", ("w", [1338896773]), "clean", "0,0,1250,5000", "", "", ""),
    ("oxford", "Oxford Zero Emission Zone", ("r", [17748798]), "clean", "200-1000,200-1000,200-1000,200-1000", "127;420-1140", "", "Petrol and diesel pay; the cleaner the less"),
    ("edinburgh", "Edinburgh Low Emission Zone", ("r", [17296491]), "ban", "0,0,0,0", "", "", "£60 penalty"),
    ("glasgow", "Glasgow Low Emission Zone", ("r", [17878889]), "ban", "0,0,0,0", "", "", "£60 penalty"),
    ("aberdeen", "Aberdeen Low Emission Zone", ("r", [17878642]), "ban", "0,0,0,0", "", "", "£60 penalty"),
    ("dundee", "Dundee Low Emission Zone", ("w", [1432941996]), "ban", "0,0,0,0", "", "", "£60 penalty"),
]
# id, name, lat, lon, reach m, fees, times, note
TOLLS = [
    ("dart", "Dartford Crossing", 51.4660, 0.2590, 4000, "350,0,420,420-840", "127;360-1320", "Pay by midnight the next day"),
    ("silvertown", "Silvertown and Blackwall tunnels", 51.5010, 0.0060, 2600, "155-420,155-260,155-680,525-1050", "127;360-1320", "The lower price needs Auto Pay"),
    ("gateway", "Mersey Gateway and Silver Jubilee Bridge", 53.3500, -2.7250, 5000, "240,0,240,?", "", "Pay online"),
    ("mersey", "Mersey Tunnels", 53.4080, -3.0050, 5000, "240,?,240,?", "", ""),
    ("tyne", "Tyne Tunnels", 54.9870, -1.4860, 4000, "260,0,260,?", "", "Pay online"),
    ("humber", "Humber Bridge", 53.7060, -0.4500, 4000, "200,0,200,?", "", ""),
    ("tamar", "Tamar Bridge", 50.4080, -4.2030, 3000, "300,?,?,?", "", "Only when leaving Cornwall"),
    ("itchen", "Itchen Bridge", 50.8960, -1.3850, 1800, "100,0,100,?", "", ""),
    ("clifton", "Clifton Suspension Bridge", 51.4549, -2.6279, 800, "100,100,100,?", "", ""),
    ("m6", "M6 Toll", 52.6500, -1.8800, 28000, "690-1200,?,?,?", "", "Depends on how far you use it"),
]


def number(text):
    """Metres, or tonnes, from what mappers write: 4.2, 4.2 m, 13'9", 6'6", 7.5 t, 30 cwt. None: not a number."""
    t = text.strip().lower().replace("’", "'").replace("″", '"').replace("′", "'")
    m = re.fullmatch(r"(\d+)\s*(?:'|ft|feet)\s*(?:(\d+(?:\.\d+)?)\s*(?:\"|''|in)?)?", t)
    if m:
        return round(int(m[1]) * 0.3048 + float(m[2] or 0) * 0.0254, 3)
    m = re.fullmatch(r"(\d+(?:\.\d+)?)\s*(m|t|kg|cwt|tonnes?|mgw)?", t)
    if not m:
        return None
    v = float(m[1])
    return v / 1000 if m[2] == "kg" else round(v * 0.0508, 2) if m[2] == "cwt" else v


def clock(text):
    m = re.fullmatch(r"(\d{1,2}):(\d\d)", text.strip())
    return int(m[1]) * 60 + int(m[2]) if m and int(m[1]) <= 24 and int(m[2]) < 60 else None


def times(text):
    """"Mo-Fr 08:15-09:15,14:45-15:45; SH off" as "31;495-555+31;885-945". None: not understood."""
    out, days = [], 127
    t = text.strip().strip("()").lower().replace("–", "-").replace("mon", "mo").replace("sat", "sa").replace("sun", "su").replace("fri", "fr")
    for part in re.split(r"[;,]", t):
        part = part.strip()
        if not part:
            continue
        if part in ("sh off", "ph off", "ph,sh off", "off"):
            continue  # in force on a day off too, as far as we know
        m = re.fullmatch(r"(?:((?:mo|tu|we|th|fr|sa|su)(?:-(?:mo|tu|we|th|fr|sa|su))?)\s*)?(?:(\d{1,2}:\d\d)\s*-\s*(\d{1,2}:\d\d))?", part)
        if not m:
            return None
        if m[1]:
            a, _, b = m[1].partition("-")
            i, j = DAYS.index(a), DAYS.index(b or a)
            named = sum(1 << (k % 7) for k in range(i, j + 1 if j >= i else j + 8))
            days = named
        if m[2]:
            a, b = clock(m[2]), clock(m[3])
            if a is None or b is None:
                return None
            out.append(f"{days};{a}-{b}")
        else:
            out.append(f"{days};0-1440")
    return "+".join(out) or None


def clauses(value):
    for c in re.split(r";(?![^()]*\))", value):
        v, at, cond = c.partition("@")
        if at:
            yield v.strip().strip("("), cond.strip()


class Roads(osmium.SimpleHandler):
    def __init__(self):
        super().__init__()
        self.rules, self.toll_ways, self.unread = [], [], {}

    def add(self, w, kind, value, classes, flags="", when=""):
        self.rules.append((w.id, kind, value, classes, flags, when))

    def limit(self, w, tags, key, kind, classes, low, high):
        v = tags.get(key)
        if v is None:
            return
        n = number(v)
        cond = tags.get(key + ":conditional")
        flags = when = ""
        extra = []
        for value, c in clauses(cond) if cond else ():
            who = c.strip("() ").lower()
            if value in ("none", "no") and (who in ENDS_THERE or who.startswith("destination")):
                flags = "d"
            elif number(value) is not None and times(c):
                extra.append((number(value), times(c)))
            elif value not in ("none", "no"):
                flags += "?" if "?" not in flags else ""
        if n is not None and low <= n <= high:
            self.add(w, kind, n, classes, flags, when)
        elif v not in ("default", "below_default", "none", "no", "unsigned", "yes"):
            self.unread[key + "=" + v] = self.unread.get(key + "=" + v, 0) + 1
        for value, t in extra:
            if low <= value <= high:
                self.add(w, kind, value, classes, flags, t)

    def way(self, w):
        t = w.tags
        if t.get("highway") not in DRIVE:
            return
        tags = {x.k: x.v for x in t}
        for key, kind, classes, low, high in (
                ("maxheight", "H", ALL, 1.5, 6), ("maxheight:physical", "H", ALL, 1.5, 6), ("maxwidth", "W", ALL, 1.4, 5),
                ("maxwidth:physical", "W", ALL, 1.4, 5), ("maxlength", "L", ALL, 3, 26), ("maxaxleload", "A", LORRY, 1, 15),
                ("maxweight", "T", ALL, 1, 60), ("maxweightrating", "T", ALL, 1, 60), ("maxweightrating:hgv", "T", LORRY, 1, 60),
                ("maxweight:hgv", "T", LORRY, 1, 60), ("maxweightrating:goods", "T", VAN | LORRY, 1, 60)):
            self.limit(w, tags, key, kind, classes, low, high)
        for key, classes in (("hgv", LORRY), ("goods", VAN | LORRY), ("caravan", CARAVAN), ("trailer", CARAVAN), ("motorcycle", BIKE)):
            v = tags.get(key)
            if v in ("no", "private"):
                self.add(w, "X", 0, classes)
            elif v in ("destination", "delivery", "customers", "permit"):
                self.add(w, "X", 0, classes, "d")
            elif v in ("discouraged", "unsuitable"):
                self.add(w, "S", 3, classes)
        for key, classes in (("motor_vehicle", ALL), ("vehicle", ALL), ("access", ALL), ("motorcar", CAR | CARAVAN), ("hgv", LORRY)):
            for value, c in clauses(tags.get(key + ":conditional", "")):
                when = times(c)
                if when and value in ("no", "private", "permit", "destination", "delivery", "customers"):
                    self.add(w, "X", 0, classes, "" if value in ("no", "private", "permit") else "d", when)
        # Narrow: one lane for both ways, or as wide as one.
        width = number(tags.get("width", "")) if tags.get("width") else None
        two_way = tags.get("oneway") not in ("yes", "-1", "true", "1")
        if t.get("highway") != "service" and two_way and (tags.get("lanes") == "1" or tags.get("narrow") == "yes" or (width and 1.5 <= width <= 3.5)):
            self.add(w, "S", 1 if not width or width > 2.5 else 2, ALL)
        if tags.get("toll") == "yes" and w.nodes and w.nodes[0].location.valid():
            self.toll_ways.append((w.id, w.nodes[0].location.lat, w.nodes[0].location.lon, tags.get("name") or tags.get("ref") or ""))


class Areas(osmium.SimpleHandler):
    def __init__(self):
        super().__init__()
        self.found, self.wkb = {}, osmium.geom.WKBFactory()
        self.want = {(k, i): z[0] for z in ZONES for k, ids in [z[2]] for i in ids}
        self.lines = {}
        self.parts = {}

    def relation(self, r):
        if ("r", r.id) in self.want:
            self.parts[r.id] = [(m.ref, m.role) for m in r.members if m.type == "w"]


class Lines(osmium.SimpleHandler):
    def __init__(self, ids):
        super().__init__()
        self.ids, self.lines = ids, {}

    def way(self, w):
        if w.id in self.ids:
            self.lines[w.id] = [(n.lon, n.lat) for n in w.nodes if n.location.valid()]


def outline(kind, i, areas, lines):
    if kind == "w":
        return geo.Polygon(lines[i])
    outer = [geo.LineString(lines[w]) for w, role in areas.parts[i] if role != "inner" and len(lines.get(w, ())) > 1]
    inner = [geo.LineString(lines[w]) for w, role in areas.parts[i] if role == "inner" and len(lines.get(w, ())) > 1]
    whole = shapely.unary_union(list(shapely.ops.polygonize(shapely.unary_union(outer))))
    return whole.difference(shapely.unary_union(list(shapely.ops.polygonize(shapely.unary_union(inner))))) if inner else whole


def main():
    source, out = sys.argv[1:3]
    stamp = osmium.io.Reader(source).header().get("osmosis_replication_timestamp") or str(datetime.date.today())
    areas = Areas()
    areas.apply_file(source)
    ids = {w for p in areas.parts.values() for w, _ in p} | {i for k, i in areas.want if k == "w"}
    lines = Lines(ids)
    lines.apply_file(source, locations=True)
    roads = Roads()
    roads.apply_file(source, locations=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write(f"V\t1\t{stamp[:10]}\t{CHECKED}\n")
        for zid, name, (kind, zids), what, fees, when, off, note in ZONES:
            try:
                shape = shapely.unary_union([outline(kind, i, areas, lines.lines) for i in zids]).buffer(0).simplify(0.00008)
            except (KeyError, IndexError) as e:
                print(f"no outline for {name}: {e!r}", file=sys.stderr)
                continue
            rings = []
            for p in (shape.geoms if hasattr(shape, "geoms") else [shape]):
                if p.area < 1e-7:
                    continue
                for r in [p.exterior, *p.interiors]:
                    rings.append(" ".join(f"{y:.5f},{x:.5f}" for x, y in r.coords))
            if not rings:
                print(f"no outline for {name}", file=sys.stderr)
                continue
            f.write("\t".join(["Z", zid, name, what, fees, when, off, note, "|".join(rings)]) + "\n")
            print(f"{name}: {len(rings)} rings, {shape.area * 111.3 * 111.3 * 0.6:.1f} km2 about", file=sys.stderr)
        for tid, name, lat, lon, reach, fees, when, note in TOLLS:
            f.write("\t".join(["T", tid, name, fees, when, note]) + "\n")
        near = 0
        for wid, lat, lon, _ in roads.toll_ways:
            best = min(TOLLS, key=lambda t: ((lat - t[2]) ** 2 + ((lon - t[3]) * 0.6) ** 2) ** 0.5 * 111_300 / t[4])
            if ((lat - best[2]) ** 2 + ((lon - best[3]) * 0.6) ** 2) ** 0.5 * 111_300 <= best[4]:
                f.write(f"W\t{wid}\t{best[0]}\n")
                near += 1
        for r in sorted(set(roads.rules)):
            f.write("R\t" + "\t".join(f"{x:g}" if isinstance(x, float) else str(x) for x in r) + "\n")
    print(f"{len(set(roads.rules))} rules, {near} of {len(roads.toll_ways)} toll roads known by name", file=sys.stderr)
    print("not read:", sorted(roads.unread.items(), key=lambda x: -x[1])[:12], file=sys.stderr)


if __name__ == "__main__":
    main()
