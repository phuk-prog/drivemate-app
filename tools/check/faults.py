#!/usr/bin/env python3
"""faults.py planted [NAME...] | random [N] [--seed S] | --list

Tests the tests: puts one mistake at a time into a copy of the code and sees whether anything notices. The code here is never touched.

planted: mistakes picked by hand, at least one for every kind of check, each with the check that has to notice it. Any that gets by is a hole
         in the tests, and an error. NAME: only those with it in their name (app, engine, or a part of the description).
random:  N small mistakes anywhere in the code that decides what is said and shown (< for >=, + for -, a number doubled). Says which nobody
         noticed, and the share of those that matter (they change something on 265 drives) that the tests with known answers caught.
         With --least P it is an error to catch less than P per cent.

CORE: the folder with uk.dmcore (build/core if not given). ANDROID_HOME for the app's.
"""
import os
import random
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CORE = os.environ.get("CORE", ROOT + "/build/core")
W = ROOT + "/build/faults"
TREE, B = W + "/tree", W + "/engine"
K = "app/src/main/java/com/drivemate/app/"
E = "engine/src/"

# what, file, as it is, as it is broken, who has to notice: tests of the app, or "engine", or a drive tool and the start of its figures
PLANTED = [
    ("app: no note when too fast", K + "routing/DriveController.kt", "if (chime && e.tSeconds", "if (false && chime && e.tSeconds", "RealAppTest"),
    ("app: a note every second when too fast", K + "routing/DriveController.kt", "CHIME_AGAIN_S = 20.0", "CHIME_AGAIN_S = -1.0", "RealAppTest"),
    ("app: no sound before a turn", K + "routing/DriveController.kt", "if (cue?.last == true) com.drivemate.app.voice.Sound.Turn", "if (cue?.last == null) com.drivemate.app.voice.Sound.Turn", "RealAppTest"),
    ("app: a danger sounds like nothing", K + "data/Danger.kt", "if (said <= Priority.Urgent) Sound.Danger", "if (said == Priority.Notice) Sound.Danger", "SoundTest"),
    ("app: the turn's sound is silent", K + "voice/Tones.kt", "listOf(587.0, 880.0)", "listOf(0.0, 0.0)", "SoundTest"),
    ("app: a sound is left out", K + "voice/Voice.kt", "line.sound == Sound.None || tts.playEarcon(", "line.sound != Sound.None || tts.playEarcon(", "SoundTest"),
    ("app: the least important first", K + "voice/Voice.kt", "queue.minByOrNull { it.priority }", "queue.maxByOrNull { it.priority }", "SoundTest"),
    ("app: a danger waits for a long notice", K + "voice/Voice.kt", "if (cannotWait(line)) cutOff()", "", "SoundTest"),
    ("app: a direction is cut off", K + "voice/Voice.kt", "if (now.priority != Priority.Notice) return false", "", "SoundTest"),
    ("app: it speaks into a phone call", K + "voice/Voice.kt", "if (inCall()) when", "if (false) when", "SoundTest,VoiceTest"),
    ("app: the music never comes back", K + "voice/Voice.kt", "audio.abandonAudioFocusRequest(r)", "", "SoundTest,VoiceTest"),
    ("app: the volume chosen is not used", K + "voice/Voice.kt", "TextToSpeech.Engine.KEY_PARAM_VOLUME, volume) }, line.id)", "TextToSpeech.Engine.KEY_PARAM_VOLUME, 1f) }, line.id)", "SoundTest"),
    ("app: it never says that it has arrived", K + "DriveNotice.kt", "s.arrived -> Words(\"You have arrived\"", "false -> Words(\"You have arrived\"", "NoticeTest"),
    ("app: a notification that makes a noise each second", K + "DriveNotice.kt", ".setOnlyAlertOnce(true)", "", "NoticeTest"),
    ("app: two notifications with one number", K + "Notices.kt", "DASHCAM = 4", "DASHCAM = 2", "NoticeTest"),
    ("app: time to leave comes hours late", K + "TripAlarm.kt", "if (p.remindMs <= now)", "if (p.remindMs <= now - 36_000_000L)", "NoticeTest"),
    ("app: a reminder nobody saw counts as given", K + "PayLater.kt", "if (hidden || driving", "if (driving", "NoticeTest"),
    ("app: a month to pay for Dartford", K + "PayLater.kt", "\"Dartford Crossing\" to Way(1,", "\"Dartford Crossing\" to Way(30,", "NoticeTest"),
    ("app: no break", K + "DriveCare.kt", "val due = rest.tick(", "val due = false && rest.tick(", "RealAppTest"),
    ("app: a drive cut off is lost", K + "DriveMateApp.kt", "if (left < 80 || moved > 60_000)", "if (left < 80_000 || moved > 60_000)", "RealAppTest"),
    ("app: ended without a yes", K + "voice/VoiceControl.kt", "Command.EndDrive -> ask(\"Shall I end the drive?\") { asks.emit(Ask.End) }", "Command.EndDrive -> { asks.tryEmit(Ask.End); say(\"Ended\") }", "VoiceControlTest"),
    ("app: the car's screen stands still", K + "car/NavScreen.kt", "trip(ui)?.let { nav.updateTrip(it) }", "", "CarScreensTest"),
    ("app: roundabouts the wrong way round in the car", K + "car/CarIcons.kt", "((out - 180.0) % 360 + 360) % 360", "((180.0 - out) % 360 + 360) % 360", "CarTest"),
    ("app: the sun on the wrong side", K + "data/SunGlare.kt", "way - s.azimuthDeg", "way + 180 - s.azimuthDeg", "FactsAndFilesTest"),
    ("app: old fuel prices", K + "online/FuelPrices.kt", "OLD_MS = 48 *", "OLD_MS = 4800 *", "FactsAndFilesTest"),

    ("app: Back leads nowhere", K + "MainScreens.kt", "screen = Screen.Preview else goHome() }", "screen = Screen.Preview }", "EveryScreenTest"),
    ("app: the card counts past the exit's lane", K + "ui/TurnCard.kt", "countdownText(s.stepIndex, s.toReadyM, arrive)", "countdownText(s.stepIndex, s.toStepM, arrive)", "ExitsAndSignsTest"),
    ("app: the wrong way waits its turn", K + "voice/Voice.kt", "return now.priority != Priority.AtOnce", "return false", "VoiceTest"),
    ("app: the voice's pace is never learnt", K + "voice/Voice.kt", "if (heardRates.size < 3) return", "return", "VoiceTest"),
    ("app: Do Not Disturb stays on", K + "QuietDrive.kt", "INTERRUPTION_FILTER_PRIORITY) phone.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_ALL)", "INTERRUPTION_FILTER_NONE) phone.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_ALL)", "NoticeTest"),
    ("app: a closed preview wipes the live roads", K + "routing/RoutingController.kt", "        closed = true\n", "", "LiveRoutingTest"),
    ("app: Home's time is never worked out", K + "MainWatch.kt", "times + (p to t)", "times", "EveryScreenTest"),

    ("engine: second left is counted wrong", E + "turn_count.cpp", "ahead == 1 ? \"second \" : \"third \"", "ahead == 2 ? \"second \" : \"third \"", "engine"),
    ("engine: the call for a turn too late", E + "call_timing.cpp", "v * 7.0 * more", "v * 2.0 * more", "engine"),
    ("engine: the lane round a roundabout is one off", E + "ring_plan.cpp", "tracks.front().in + 1,", "tracks.front().in + 2,", "engine"),
    ("engine: wrong way is never seen", E + "wrong_way.cpp", "gone >= 50.0) on_ = true", "gone >= 50000.0) on_ = true", "engine"),
    ("engine: a closed road is only trouble", E + "navigator_say.cpp", "i.kind == IncidentKind::Closed ? Alert::Closed", "i.kind == IncidentKind::None ? Alert::Closed", "engine"),
    ("engine: exits from here are one off", E + "navigator_say.cpp", "\"Take the \" + ordinal(left) + \" exit from here\"", "\"Take the \" + ordinal(left + 1) + \" exit from here\"", "ring_eval ring."),
    ("engine: a missed exit is noticed late", E + "navigator_follow.cpp", "const bool fork = now.fork = parted_ >= 2;", "const bool fork = now.fork = parted_ >= 60;", "exit_miss_eval exit_miss."),
    ("engine: no word of a camera", E + "navigator_say.cpp", "if (!cfg_.warnCameras) return;", "return;", "drive_eval synthetic."),
    ("engine: no word of a lower limit", E + "navigator_say.cpp", "s.speedLimitMph < 40 ||", "s.speedLimitMph < 400 ||", "drive_eval synthetic."),
    ("engine: lines as long as they come", E + "spoken_line.cpp", "  if (wordsIn(line) <= kWordsInALine) return line;", "  if (!line.empty()) return line;", "engine"),
    ("engine: a second turn with the same words is left out", E + "navigator_say.cpp", "if (!bare || text != bare) return;", "return;", "drive_eval synthetic."),
    ("engine: the pace of the voice is not reckoned with", E + "call_timing.cpp", "static_cast<double>(words.size()) / rate;", "static_cast<double>(words.size()) / (rate * 0 + kLettersPerS);", "engine"),
    ("engine: the call for an exit without its lane", E + "navigator_say.cpp", "callV, fast, lateS, cfg_.more, cfg_.lettersPerS) + c.leadM;", "callV, fast, lateS, cfg_.more, cfg_.lettersPerS);", "exits_eval exits."),
    ("engine: an exit from any lane", E + "guidance_lanes.cpp", "  if (first == n || s.lanes.use[lane(first)]) return;", "  return;", "engine"),
    ("engine: a town cut at a compass word", E + "guidance_ctx.hpp", "(to == part.size() || part[to] == ' ')", "(to == part.size() || part[to] != '\\0')", "engine"),
    ("engine: online lanes light the wrong side", E + "provider.cpp", "  LaneHint x = byArrows(h, s);", "  LaneHint x = byArrows(h, s);\n  if (!x.use.empty()) return h;", "exit_lanes_eval exit_lanes."),
]


def sh(cmd, cwd=TREE, t=900, env=None):
    try:
        return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=t, env={**os.environ, **(env or {})})
    except subprocess.TimeoutExpired:
        return None


def tree():
    os.makedirs(W, exist_ok=True)
    if os.path.exists(TREE):
        shutil.rmtree(TREE)
    # The code as it is now, changes not yet kept included.
    files = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True).stdout.splitlines()
    for f in files:
        if os.path.isfile(os.path.join(ROOT, f)):
            os.makedirs(os.path.dirname(os.path.join(TREE, f)), exist_ok=True)
            shutil.copy2(os.path.join(ROOT, f), os.path.join(TREE, f))
            if f.startswith("engine/"):
                os.utime(os.path.join(TREE, f))  # built anew: what was built last time may still have a mistake in it


def side():
    return ",".join(f"{TREE}/app/src/main/assets/roadside/{n}.tsv" for n in ("uk-cameras", "uk-lanes", "uk-lane-links", "uk-lanes-checked", "uk-lanes-reviewed"))


M = [CORE + "/uk.dmcore", CORE + "/uk.dmcore.ways"]
REF = TREE + "/tools/check/reference/"


def build(*targets):
    if not os.path.exists(B + "/build.ninja"):
        r = sh(["cmake", "-S", TREE + "/engine", "-B", B, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DDM_BUILD_TESTS=ON"], W)
        if r.returncode:
            sys.exit(r.stderr)
    r = sh(["cmake", "--build", B, "--target", *targets], W, 1800)
    return r is not None and r.returncode == 0


def tests():
    r = sh([B + "/dm_engine_tests"], W, 120)
    return r is None or r.returncode != 0


def figures(tool, start):
    """The figures of one drive tool that are worse than they should be."""
    cmd = {"ring_eval": [*M, side(), REF + "roundabouts.txt", "8", "0"], "exit_miss_eval": [*M, side(), REF + "journeys.tsv", "200"],
           "drive_eval": [*M, "synthetic", REF + "journeys.tsv", "--roadside", side()], "exit_lanes_eval": M,
           "exits_eval": [*M, side(), "1000"]}[tool]
    r = sh([f"{B}/dm_{tool}", *cmd], W, 900)
    if r is None:
        return ["did not end"]
    open(W + "/figures.txt", "w").write(r.stdout)
    q = sh([sys.executable, "tools/check/check_metrics.py", W + "/figures.txt", "tools/check/baseline.json"])
    return [l.strip() for l in q.stdout.splitlines() if l.startswith(start) and "WORSE" in l]


def app(classes):
    cmd = ["./gradlew", ":app:testDebugUnitTest", "--console=plain", "-x", "fetchMapBase"]
    for c in classes.split(","):
        cmd += ["--tests", "*." + c]
    r = sh(cmd, TREE, 900, {"DM_HOST_JNI_DIR": os.environ.get("DM_HOST_JNI_DIR", ROOT + "/build/hostjni")})
    if r is None:
        return True, "did not end"
    text = r.stdout + r.stderr
    if re.search(r"^e: ", text, re.M):
        sys.exit("the broken code does not build:\n" + "\n".join(l for l in text.splitlines() if l.startswith("e: ")))
    failed = re.findall(r"^\w+ > (\S+).* FAILED", text, re.M)
    if r.returncode and not failed:
        sys.exit("the tests did not run:\n" + text[-3000:])
    return bool(failed), ", ".join(failed[:3])


def planted(only):
    tree()
    todo = [p for p in PLANTED if not only or any(o in p[0] for o in only)]
    missed = 0
    tools = {"dm_" + p[4].split()[0] for p in todo if " " in p[4]}
    # Without a mistake nothing may be noticed: else all that follows says nothing.
    if any(p[4] == "engine" or " " in p[4] for p in todo):
        if not build("dm_engine_tests", *tools) or tests():
            sys.exit("the engine's tests fail before anything is broken")
    if any(p[0].startswith("app") for p in todo):
        bad, which = app(",".join(sorted({c for p in todo if p[0].startswith("app") for c in p[4].split(",")})))
        if bad:
            sys.exit(f"the app's tests fail before anything is broken: {which}")
    for what, file, old, new, who in todo:
        path = os.path.join(TREE, file)
        was = open(path).read()
        if was.count(old) != 1:
            print(f"STALE   {what}: {file} has \"{old}\" {was.count(old)} times: put the mistake right in faults.py"); missed += 1
            continue
        began = time.time()
        open(path, "w").write(was.replace(old, new))
        try:
            if what.startswith("app"):
                seen, by = app(who)
            elif who == "engine":
                seen, by = (tests(), "engine tests") if build("dm_engine_tests") else sys.exit(f"{what}: does not build")
            else:
                tool, start = who.split()
                if not build("dm_" + tool):
                    sys.exit(f"{what}: does not build")
                bad = figures(tool, start)
                seen, by = bool(bad), "; ".join(re.sub(r"\s+", " ", b) for b in bad[:2])
        finally:
            open(path, "w").write(was)
            os.utime(path)
        print(f"{'NOTICED' if seen else 'MISSED '} {what} ({time.time() - began:.0f} s){': ' + by if seen else ''}", flush=True)
        missed += not seen
    print(f"\n{len(todo) - missed} of {len(todo)} mistakes noticed")
    return missed


FILES = ["guidance_junctions.cpp", "guidance_roundabouts.cpp", "guidance_road.cpp", "guidance_finish.cpp", "guidance_lanes.cpp", "guidance_sections.cpp", "navigator.cpp", "navigator_follow.cpp", "navigator_say.cpp", "call_timing.cpp", "turn_count.cpp", "lane_signs.cpp", "lanes.cpp", "ring_plan.cpp", "wrong_way.cpp", "provider.cpp"]
SWAPS = [(" < ", " >= "), (" > ", " <= "), (" <= ", " > "), (" >= ", " < "), (" && ", " || "), (" || ", " && "), (" == ", " != "), (" + ", " - "), (" - ", " + ")]


def places(text):
    out = []
    for n, line in enumerate(text.split("\n")):
        code = line.split("//")[0]
        if '"' in code or "template" in code or "<<" in code or "for (" in code or code.strip().startswith(("#", "using", "}")):
            continue
        for a, b in SWAPS:
            out += [(n, m.start(), m.end(), b) for m in re.finditer(re.escape(a), code)]
        out += [(n, m.start(), m.end(), f"{float(m[1]) * 2:.2f}") for m in re.finditer(r"(?<![\w.])(\d+\.\d+)(?![\w.])", code) if float(m[1]) > 1]
    return out


def record(to):
    r = sh([B + "/dm_record_dump", *M, W + "/journeys.tsv", side(), to], W, 600)
    return r is not None and r.returncode == 0


def some(n, seed, least):
    tree()
    open(W + "/journeys.tsv", "w").write(open(REF + "journeys.tsv").read() + open(REF + "hard-journeys.tsv").read())
    if not build("dm_engine_tests", "dm_record_dump") or tests() or not record(W + "/right.txt"):
        sys.exit("the engine's tests fail before anything is broken")
    right = open(W + "/right.txt").read()
    rnd = random.Random(seed)
    print(f"seed {seed}")
    tally = {"known answers": 0, "only the record": 0, "nothing changed": 0}
    k = 0
    while k < n:
        f = FILES[k % len(FILES)] if n >= len(FILES) else rnd.choice(FILES)
        path = f"{TREE}/{E}{f}"
        was = open(path).read()
        line, a, b, new = rnd.choice(places(was))
        text = was.split("\n")
        old = text[line]
        text[line] = old[:a] + new + old[b:]
        open(path, "w").write("\n".join(text))
        try:
            if not build("dm_engine_tests", "dm_record_dump"):
                continue
            k += 1
            by = "known answers" if tests() else "only the record" if not record(W + "/now.txt") or open(W + "/now.txt").read() != right else "nothing changed"
        finally:
            open(path, "w").write(was)
        tally[by] += 1
        print(f"{by:16s} {f}:{line + 1} {old[a:b].strip()} -> {new.strip()}   {old.strip()[:110]}", flush=True)
    real = tally["known answers"] + tally["only the record"]
    share = 100 * tally["known answers"] / max(real, 1)
    print(f"\n{n} mistakes: {tally['known answers']} caught by the tests with known answers, {tally['only the record']} more by the record of 265 drives (same.sh), {tally['nothing changed']} changed nothing there")
    print(f"METRIC faults.caught_pct {share:.0f}")
    return share < least


def main():
    a = sys.argv[1:]
    if not a or a[0] in ("-h", "--help"):
        return print(__doc__)
    if a[0] == "--list":
        return print("\n".join(p[0] for p in PLANTED))
    val = lambda k, d: type(d)(a[a.index(k) + 1]) if k in a else d
    if a[0] == "planted":
        return sys.exit(planted(a[1:]) > 0)
    if a[0] == "random":
        return sys.exit(some(int(a[1]) if len(a) > 1 and a[1].isdigit() else 20, val("--seed", int(time.time() // 604800)), val("--least", 0.0)))
    sys.exit(__doc__)


main()
