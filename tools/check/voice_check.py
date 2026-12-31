#!/usr/bin/env python3
"""voice_check.py VOICE.jsonl [--list CHECK] [--size N] [--plant]: is everything said in time, once, and in plain UK English?

VOICE is dm_voice_dump's. Two clocks: when a line starts, and when its last word is out, at 14 characters a second (about
165 words a minute, a phone's normal voice), each line waiting for the one before it, as the app's voice does.
--plant puts one kind of mistake in at a time and proves that its check notices.
"""
import collections
import copy
import json
import re
import sys

RATE, START = 14.0, 0.3
ROUNDABOUT, CONTINUE = 11, 1
SHORT = re.compile(r"^(Turn|Bear|Sharp) (left|right)$")
WARN = re.compile(r"camera|Speed limit|Average speed|^Continue on|^Head |destination|have arrived|to go straight on|lanes? to stay on|GPS")

KEEP = re.compile(r"^Use the .* to stay on ")  # the lane says where to keep: that is the call


def act(x):
    return not x["text"].startswith("In ") and not WARN.search(re.sub(r", then your destination.*", "", x["text"].split(". Speed limit")[0]))


def lines(j):
    free = 0.0
    for x in j["says"]:
        x["from"] = max(x["t"], free)
        free = x["till"] = x["from"] + START + len(x["text"]) / RATE
    return j["says"]


def check(journeys):
    n, bad = collections.Counter(), collections.defaultdict(list)
    for j in journeys:
        says, steps = lines(j), j["steps"]
        note = lambda kind, x, what: bad[kind].append(f"{j['id']} {x['lat']:.5f},{x['lon']:.5f} {what}")
        heard = collections.defaultdict(list)
        for x in says:
            if x["step"] >= 0 and (act(x) or KEEP.match(x["text"])) or x["text"].startswith("In ") and not re.search(r"to go straight on|your destination", x["text"]):
                more = x["text"].count(", then ") if act(x) else 0
                for c in range(more + 1):
                    heard[x["step"] + c].append((x, c))
        for k in range(1, len(steps) - 1):
            s = steps[k]
            if s["reach"] < 0:
                continue
            n["cards"] += 1
            calls = [(x, c) for x, c in heard[k] if x["t"] < s["reach"]]
            acts = [(x, c) for x, c in calls if act(x) and not SHORT.match(x["text"])]
            done = max(0, steps[k - 1]["left"] if k > 1 else 0)
            room = s["reach"] - done
            if not calls:
                note("said before the junction", s, f"never said: {s['text']}")
                continue
            # Time to act: from the start of the first word of anything that names this turn, to the turn. Only where the road gives it.
            fast = bool(s["fast"])
            need = 7 if fast else 4
            first = min(x["from"] for x, _ in calls)
            if s["reach"] > need + 1:
                kind = "time to act, fast road" if fast else "time to act, town"
                n[kind] += 1
                if s["reach"] - first < need:
                    note(kind, s, f"{s['reach'] - first:.1f} s: {s['text']} (the turn before was {room:.0f} s back)")
                # And the last word out, two seconds before.
                n["last word in time"] += 1
                if acts and min(x["till"] for x, _ in acts) > s["reach"] - 0.5:
                    x = min((x for x, _ in acts), key=lambda x: x["till"])
                    note("last word in time", s, f"ends {s['reach'] - x['till']:.1f} s before the turn: {x['text']}")
            if room >= 40:
                n["early call"] += 1
                if not any(x["text"].startswith("In ") for x, _ in calls):
                    note("early call", s, f"{room:.0f} s of room: {s['text']}")
            # In town, the short reminder.
            called = None  # the full call: on a road with no name it has the same words ("Turn right")
            for x, _ in heard[k]:
                if act(x) and (called is None or not SHORT.match(x["text"])):
                    called = x
                elif SHORT.match(x["text"]):
                    n["reminders"] += 1
                    between = [m for m in j["junctions"] if x["along"] + 6 < m < s["at"] - 3]
                    side = x["text"].split()[1]
                    if between:
                        note("reminder muddled", x, f"'{x['text']}' with another road first, {x['to']:.0f} m before {s['text']}")
                    elif side not in s["text"].lower():
                        note("reminder muddled", x, f"'{x['text']}' for {s['text']}")
                    elif not 8 <= x["to"] <= 45:
                        note("reminder place", x, f"{x['to'] / 0.9144:.0f} yards before {s['text']}")
            if not fast and s["type"] in (4, 5) and 0 < s["mph"] <= 40 and room > 12 and steps[k + 1]["at"] - s["at"] > 80 and s["at"] - max((m for m in j["junctions"] if m < s["at"] - 3), default=0) > 40 and called and called["to"] - called["v"] * (called["till"] - called["t"] + 3.5) > 27:
                # (Only where the full call was over some three seconds before that: else it is still in the driver's ear.)
                n["reminder due"] += 1
                if not any(SHORT.match(x["text"]) and x is not called for x, _ in heard[k]):
                    note("reminder missing", s, s["text"])
        for a, b in zip(says, says[1:]):
            n["lines"] += 1
            if b["t"] - a["t"] < 1.5:
                note("under 1.5 s apart", b, f"{a['text']} / {b['text']}")
            if b["t"] < a["from"] + START + len(a["text"]) / RATE - 1.0:
                note("starts before the last is done", b, f"{a['till'] - b['t']:.1f} s too soon: {a['text']} / {b['text']}")
            if re.search("camera|^Speed limit|use the", b["text"]) and b["along"] - a["along"] > 150 or "sharp bend" in a["text"]:
                pass  # another camera, limit sign or place to choose a lane; a bend, and then what comes after it
            elif a["text"] == b["text"] and b["t"] - a["t"] < 60 and not (SHORT.match(b["text"]) and a["step"] == b["step"] and b["to"] <= 45):
                note("said twice", b, a["text"])
            elif a["step"] == b["step"] and act(a) and act(b) and not SHORT.match(b["text"]):
                note("said twice", b, f"{a['text']} / {b['text']}")
            elif act(a) and act(b) and ", then " in a["text"] and a["text"].split(", then ")[-1].lower()[:12] == b["text"].lower()[:12] and b["t"] - a["t"] < 8:
                n["the 'then' turn said again within 8 s"] += 1
        for x in says:
            n["said"] += 1
            t = x["text"]
            if re.search(r"\b(metres?|kilomet\w+|km|kph|feet|traffic circle|freeway|highway|gas station|exit ramp)\b", t):
                note("units and UK English", x, t)
            if re.search(r"\(|\)|/|;|&|  |\b(Rd|Ave|Ln|Dr|Hosp|Ctr|Ctre|Wst|Jct|Int|yds|mi|mph)\b\.?|[A-Z]{4,}", re.sub(r"\(M\)", "", t)) or re.search(r"\bSt\b(?!\.? [A-Z])", t):
                note("names said properly", x, t)
            if t.startswith("In ") and x["step"] >= 0:
                m = re.match(r"In (?:(\d+) yards|(half a mile|three quarters of a mile|1 mile|1 and a half miles|(\d+) miles)|(\d+) and a half miles)", t)
                real = x["to"] / 0.9144
                want = None if not m else float(m[1]) if m[1] else {"half a mile": 880, "three quarters of a mile": 1320, "1 mile": 1760, "1 and a half miles": 2640}.get(m[2])
                if not m:
                    note("units and UK English", x, t)
                elif want and "straight on" not in t and "to stay on" not in t:
                    n["distances"] += 1
                    if abs(want - real) > max(35, 0.27 * real):
                        note("distance", x, f"{real:.0f} yards away: {t}")
    return n, bad


OF = [("said before the junction", "cards"), ("time to act, town", "time to act, town"), ("time to act, fast road", "time to act, fast road"), ("last word in time", "last word in time"), ("early call", "early call"),
      ("reminder missing", "reminder due"), ("reminder muddled", "reminders"), ("reminder place", "reminders"), ("under 1.5 s apart", "lines"), ("starts before the last is done", "lines"), ("said twice", "lines"),
      ("units and UK English", "said"), ("names said properly", "said"), ("distance", "distances")]


def plants():
    turn = lambda j: next((k for k, s in enumerate(j["steps"]) if 0 < k < len(j["steps"]) - 1 and s["type"] in (4, 5) and s["reach"] > 30), None)

    def silent(j):
        k = turn(j)
        if k is None:
            return False
        j["says"] = [x for x in j["says"] if not (k - 2 <= x["step"] <= k)]

    def late(j):
        k = turn(j)
        if k is None:
            return False
        for x in j["says"]:
            if k - 2 <= x["step"] <= k:
                x["t"] = max(x["t"], j["steps"][k]["reach"] - 1.0)

    def early(j):
        due = next((k for k in range(1, len(j["steps"]) - 1) if j["steps"][k]["reach"] - max(0, j["steps"][k - 1]["left"]) >= 45), None)
        if due is None:
            return False
        j["says"] = [x for x in j["says"] if not (x["step"] == due and x["text"].startswith("In "))]

    def close(j):
        j["says"][1]["t"] = j["says"][0]["t"] + 1.0

    def twice(j):
        x = next((x for x in j["says"] if act(x) and not SHORT.match(x["text"])), None)
        if x is None:
            return False
        y = dict(x)
        y["t"] += 5
        j["says"].insert(j["says"].index(x) + 1, y)

    def metric(j):
        x = next((x for x in j["says"] if "yards" in x["text"]), None)
        if x is None:
            return False
        x["text"] = x["text"].replace("yards", "metres")

    def short(j):
        x = next((x for x in j["says"] if x["text"].endswith(" Road")), None)
        if x is None:
            return False
        x["text"] = x["text"][:-5] + " Rd"

    def wrong_side(j):
        x = next((x for x in j["says"] if SHORT.match(x["text"])), None)
        if x is None:
            return False
        x["text"] = x["text"].replace("left", "RIGHT").replace("right", "left").replace("RIGHT", "right")

    def far(j):
        x = next((x for x in j["says"] if re.match(r"In \d+ yards, (turn|at)", x["text"])), None)
        if x is None:
            return False
        x["text"] = re.sub(r"In \d+", "In 600", x["text"])

    return [("a turn not said", "said before the junction", silent), ("said a second before", "time to act, town", late), ("no early call", "early call", early), ("two lines a second apart", "under 1.5 s apart", close),
            ("said twice", "said twice", twice), ("metres", "units and UK English", metric), ("Rd", "names said properly", short), ("reminder for the wrong side", "reminder muddled", wrong_side), ("a wrong distance", "distance", far)]


def main():
    journeys = [json.loads(x) for x in open(sys.argv[1])]
    if "--size" in sys.argv:
        size = int(sys.argv[sys.argv.index("--size") + 1])
        journeys = [journeys[k * len(journeys) // size] for k in range(min(size, len(journeys)))]
    n, bad = check(journeys)
    print(f"{len(journeys)} drives, {sum(j['metres'] for j in journeys) / 1609.344:.0f} miles, {n['said']} lines, {n['cards']} cards; new routes for nothing: {sum(j['reroutes'] for j in journeys)}; arrivals said: {sum(j['arrived'] for j in journeys)}")
    for kind, of in OF:
        print(f"  {kind:32} {len(bad[kind]):4} of {n[of]:5} ({100 * len(bad[kind]) / max(1, n[of]):.2f}%)")
    print("  the 'then' turn said again within 8 s:", n["the 'then' turn said again within 8 s"])
    # How much a driver has to listen to. No line says so by itself, so these are held against the last figures.
    said = [x["text"] for j in journeys for x in j["says"]]
    words = sorted(len(t.split()) for t in said)
    print(f"METRIC voice.lines_a_turn {len(said) / max(1, n['cards']):.2f}")
    print(f"METRIC voice.words_a_line {sum(words) / max(1, len(words)):.2f}")
    print(f"METRIC voice.longest_words {words[-1]}")
    print(f"METRIC voice.over_20_words_pct {100 * sum(w > 20 for w in words) / max(1, len(words)):.2f}")
    # The table of the audit of 31 December 2026: how much a driver has to listen to.
    every = [START + len(x["text"]) / RATE for j in journeys for x in j["says"]]
    minutes = [sum(START + len(y["text"]) / RATE for y in j["says"] if x["t"] <= y["t"] < x["t"] + 60) for j in journeys for x in j["says"]]
    driven = sum(max(s["reach"] for s in j["steps"]) for j in journeys)
    print(f"METRIC voice.talking_pct {100 * sum(every) / max(1.0, driven):.2f}")
    print(f"METRIC voice.over_12_words_pct {100 * sum(w > 12 for w in words) / max(1, len(words)):.2f}")
    print(f"METRIC voice.over_7_seconds {sum(s > 7 for s in every)}")
    print(f"METRIC voice.busiest_minute_s {max(minutes, default=0):.1f}")
    print(f"METRIC voice.faults {sum(len(bad[kind]) for kind, _ in OF)}")
    if "--list" in sys.argv:
        for x in bad[sys.argv[sys.argv.index("--list") + 1]][:60]:
            print("   ", x)
    if "--plant" in sys.argv:
        blind = 0
        print("\nMistakes put in on purpose:")
        for what, kind, make in plants():
            js = copy.deepcopy(journeys)
            put = sum(make(j) is not False for j in js)
            more = len(check(js)[1][kind]) - len(bad[kind])
            ok = put and more >= 0.7 * put
            blind += not ok
            print(f"  {what:30} {put:3} put in, {more:3} more found by '{kind}'" + ("" if ok else "   BLIND"))
        print("FAIL" if blind else "PASS")
        return bool(blind)


if __name__ == "__main__":
    sys.exit(main())
