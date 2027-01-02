"""The drives of app_lane.sh: opens the app at a destination, presses GO, and moves the emulator's GPS along the true road once a second."""
import json
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

batch, out, cold, warm, hot = sys.argv[1:6]
APP = "com.drivemate.app"


def adb(*a):
    return subprocess.run(["adb", *a], capture_output=True, text=True, timeout=120).stdout


def screen():
    adb("shell", "uiautomator", "dump", "/sdcard/ui.xml")
    try:
        return [(n.get("text") or n.get("content-desc") or "", n.get("bounds")) for n in ET.fromstring(adb("shell", "cat", "/sdcard/ui.xml")).iter("node")]
    except ET.ParseError:
        return []


def press(word, wait=30):
    until = time.time() + wait
    while time.time() < until:
        for text, where in screen():
            if text == word:
                a, b, c, d = map(int, re.findall(r"\d+", where))
                adb("shell", "input", "tap", str((a + c) // 2), str((b + d) // 2))
                return True
        time.sleep(1)
    return False


def memory():
    m = re.search(r"TOTAL PSS:\s+(\d+)", adb("shell", "dumpsys", "meminfo", APP))
    return int(m[1]) / 1024 if m else 0


drives = [d for d in map(json.loads, open(batch)) if "error" not in d and d["band"] == "local"][:1]
mem, results = [], []
for d in drives:
    plan = d["routes"][0]
    (lat, lon), pts = d["from"], plan["points"]
    adb("emu", "geo", "fix", str(lon), str(lat))
    time.sleep(3)
    adb("shell", "am", "start", "-W", "-a", "android.intent.action.VIEW", "-d", f"google.navigation:q={d['to'][0]},{d['to'][1]}", "-n", APP + "/.MainActivity")
    began = press("GO")
    # At an even pace, at the plan's own average speed.
    at, total = plan["at"], plan["at"][-1]
    step, m, k, arrived = total / max(plan["seconds"], 1), 0.0, 1, False
    while began and m < total + 30 * step and not arrived:
        t = time.time()
        while k < len(at) - 1 and at[k] < m:
            k += 1
        f = min(max((m - at[k - 1]) / max(at[k] - at[k - 1], .01), 0), 1)
        y, x = (pts[k - 1][i] + (pts[k][i] - pts[k - 1][i]) * f for i in (0, 1))
        adb("emu", "geo", "fix", f"{x:.6f}", f"{y:.6f}", "20", "10", f"{step * 1.94384:.1f}")
        if int(m / step) % 30 == 0:
            mem.append(memory())
        if m > total - 60:
            arrived = any("You have arrived" in text or text == "Arrived" for text, _ in screen())
        m += step
        time.sleep(max(0, 1 - (time.time() - t)))
    results.append({"id": d["id"], "started": began, "arrived": arrived})
    adb("shell", "am", "force-stop", APP)
log = adb("logcat", "-d")
crashes = len(re.findall(r"FATAL EXCEPTION|Fatal signal", log))
anrs = log.count("ANR in " + APP)
p95 = lambda s: sorted(map(int, s.split()))[int(.95 * (len(s.split()) - 1) + .5)]
n = max(1, len(results))
json.dump({"app": {"cold": p95(cold), "warm": p95(warm), "hot": p95(hot), "memory": sorted(mem)[len(mem) // 2] if mem else 0, "memory_peak": max(mem, default=0),
                   "crash_free": 100 * (1 - min(crashes, n) / n), "anr": 100 * anrs / n}, "drives": results, "crashes": crashes, "anrs": anrs}, open(out, "w"), indent=1)
open(out + ".log", "w").write(log)
print(open(out).read())
sys.exit(1 if crashes or anrs or not all(r["started"] and r["arrived"] for r in results) else 0)
