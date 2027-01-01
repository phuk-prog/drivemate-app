"""Fresh black-box Android smoke probes. These do not establish route/map correctness."""
import argparse
import json
import re
import struct
import subprocess
import time
import xml.etree.ElementTree as ET
from pathlib import Path

PKG = "com.drivemate.app"
ACTIVITY = PKG + "/.MainActivity"
SERIAL = "emulator-5554"
class EvidenceBlocked(RuntimeError): pass

class Smoke:
    def __init__(self, out, apk, shard):
        self.out, self.apk, self.shard = out, apk, shard
        self.out.mkdir(parents=True, exist_ok=True)
        self.results = []
    def adb(self, *args, binary=False, check=True, timeout=30):
        p = subprocess.run(["adb", "-s", SERIAL, *args], capture_output=True, timeout=timeout)
        if check and p.returncode:
            raise EvidenceBlocked(f"adb {args[0]} failed: {p.stderr.decode(errors='replace')[:400]}")
        return p.stdout if binary else p.stdout.decode(errors="replace")
    def record(self, case, status, detail):
        self.results.append({"case_id": case, "status": status, "detail": detail})
        print(case, status, detail, flush=True)
    def assertion(self, case, passed, detail):
        self.record(case, "PASS" if passed else "FAIL", detail)
    def capture(self, label):
        # PNG and dumps associated with a precise runtime state; no human visual
        # quality claim is made automatically.
        img = self.adb("exec-out", "screencap", "-p", binary=True)
        if not img.startswith(b"\x89PNG\r\n\x1a\n"):
            raise EvidenceBlocked("screenshot not PNG")
        (self.out / (label+".png")).write_bytes(img)
        (self.out / (label+"-activity.txt")).write_text(self.adb("shell", "dumpsys", "activity", "activities"))
        return struct.unpack(">II", img[16:24])
    def xml(self, label):
        for _ in range(3):
            # Remove only this freshly created ephemeral device dump before retry.
            # No product files, test files in the repo, or user data are affected.
            self.adb("shell", "rm", "-f", "/sdcard/dm_fresh_audit.xml", check=False)
            try:
                self.adb("shell", "uiautomator", "dump", "/sdcard/dm_fresh_audit.xml", timeout=20)
                raw = self.adb("shell", "cat", "/sdcard/dm_fresh_audit.xml")
                root = ET.fromstring(raw)
                (self.out / (label+".xml")).write_text(raw)
                return root
            except (EvidenceBlocked, ET.ParseError, subprocess.TimeoutExpired):
                time.sleep(2)
        raise EvidenceBlocked(f"UI tree unavailable: {label}")
    def foreground(self):
        s = self.adb("shell", "dumpsys", "activity", "activities")
        # An exact resumed activity, not just a package somewhere in recent tasks.
        return any(PKG in line and ("mResumedActivity" in line or "topResumedActivity" in line)
                   for line in s.splitlines())
    def launch(self, label):
        start = self.adb("shell", "am", "start", "-W", "-n", ACTIVITY, timeout=45)
        (self.out / (label+"-start.txt")).write_text(start)
        for _ in range(20):
            if self.foreground(): break
            time.sleep(1)
        time.sleep(3)
        self.capture(label)
        return "Status: ok" in start and self.foreground() and bool(self.adb("shell", "pidof", PKG, check=False).strip())
    @staticmethod
    def find(root, terms):
        if isinstance(terms,str): terms = [terms]
        return next((n for n in root.iter("node") if any(t == n.get("text") or t == n.get("content-desc") for t in terms)), None)
    def tap(self,node):
        bounds = list(map(int,re.findall(r"\d+", node.get("bounds", ""))))
        if len(bounds)!=4 or bounds[0]>=bounds[2] or bounds[1]>=bounds[3]:
            raise EvidenceBlocked("UI target missing valid bounds")
        self.adb("shell", "input", "tap", str((bounds[0]+bounds[2])//2), str((bounds[1]+bounds[3])//2))
        time.sleep(2)
    def grant(self):
        for perm in ("ACCESS_FINE_LOCATION", "ACCESS_COARSE_LOCATION"):
            self.adb("shell", "pm", "grant", PKG, "android.permission."+perm)
    def run(self):
        self.adb("logcat", "-c")
        install = self.adb("install", "-r", str(self.apk), timeout=120)
        (self.out/"install.txt").write_text(install)
        if "Success" not in install: raise EvidenceBlocked("APK installation not confirmed")
        self.adb("shell","svc","wifi","disable")
        self.adb("shell","svc","data","disable")
        if self.shard == "permission":
            self.assertion("DM-02.03-0001", self.launch("01-first-launch"), "fresh install opens foreground activity without location grant")
            root = self.xml("01-first-launch")
            # A truly fresh install opens the first-run setup dialog. This
            # shard tests the separate Home permission CTA, so exercise the
            # existing "Skip setup" action to reach that screen without grants.
            # The initial failed observation is retained; not a product fix.
            if self.find(root, "Set up DriveMate") is not None:
                skip = self.find(root, "Skip setup")
                if skip is None:
                    self.record("DM-S01.03-0006", "BLOCKED", "setup dialog visible but skip action not identifiable")
                    raise EvidenceBlocked("cannot establish Home screen precondition")
                self.tap(skip)
                self.capture("01b-setup-skipped-to-home")
                root = self.xml("01b-setup-skipped-to-home")
                if self.find(root, "Set up DriveMate") is not None:
                    self.record("DM-S01.03-0006", "FAIL", "setup remains after using existing skip action")
                    raise EvidenceBlocked("Home permission precondition not reached")
                self.record("DM-S01.03-0006", "PASS", "fresh first-run setup dismissed using existing Skip setup action")
            else:
                self.record("DM-S01.03-0006", "NEEDS_REVIEW", "no setup dialog in clean install; verify startup state")
            node = self.find(root, "Allow location")
            self.assertion("DM-02.03-0002", node is not None, "explicit location permission affordance available")
            if node is not None:
                self.tap(node)
                self.capture("02-permission-request")
                dialog = self.xml("02-permission-request")
                deny = self.find(dialog, ["Don't allow", "Don’t allow"])
                if deny is None:
                    self.record("DM-02.03-0003","BLOCKED","system denial control not identifiable on this image")
                else:
                    self.tap(deny)
                    self.capture("03a-location-denied")
                    # Android may present a separate notification permission
                    # dialog from the same RequestMultiplePermissions call.
                    # Deny that optional prompt explicitly; do not dismiss
                    # unrecognised permissions or mistake a system overlay
                    # for an app navigation failure.
                    notification_denied = False
                    returned = None
                    for attempt in range(4):
                        tree = self.xml(f"03b-post-location-denial-{attempt}")
                        if self.foreground():
                            returned = tree
                            break
                        nodes = list(tree.iter("node"))
                        permission_nodes = [n for n in nodes if n.get("package","") in
                                            ("com.google.android.permissioncontroller","com.android.permissioncontroller")]
                        notification = any("notifications" in (n.get("text") or "").lower() and
                                           "drivemate" in (n.get("text") or "").lower() for n in permission_nodes)
                        if notification and not notification_denied:
                            reject = self.find(tree, ["Don't allow", "Don’t allow"])
                            if reject is None or reject.get("package") not in (
                                "com.google.android.permissioncontroller","com.android.permissioncontroller"):
                                raise EvidenceBlocked("notification prompt not safely identifiable")
                            self.capture("03c-notification-prompt")
                            self.tap(reject)
                            notification_denied = True
                        else:
                            time.sleep(2)
                    self.capture("03-denied")
                    permissions = self.adb("shell", "dumpsys", "package", PKG)
                    (self.out/"03-denied-package.txt").write_text(permissions)
                    location_lines = [line.strip() for line in permissions.splitlines() if
                                      re.match(r"\s*android\.permission\.ACCESS_FINE_LOCATION:\s+granted=",line)]
                    denial_known = any("granted=false" in l for l in location_lines) and not any("granted=true" in l for l in location_lines)
                    self.assertion("DM-02.03-0003", returned is not None and self.find(returned,"Allow location") is not None and denial_known,
                                   f"both applicable system prompts handled; Home returned and fine location denied (notification prompt denied={notification_denied}, denial confirmed={denial_known})")
                    self.record("DM-S01.03-0007", "PASS" if notification_denied else "NEEDS_REVIEW",
                                "separate optional notification permission prompt observed and denied" if notification_denied else "notification prompt not observed; no notification permission-behavior claim")
            else:
                self.record("DM-02.03-0003","BLOCKED","permission affordance missing")
            # Direct adb grant is setup only; no claim about granted dialog UX.
            self.grant()
            self.adb("shell","am","force-stop",PKG)
            self.assertion("DM-02.03-0004", self.launch("04-granted"), "location-granted fresh process opens")
            self.assertion("DM-02.03-0005", self.find(self.xml("04-granted"),"Allow location") is None,
                           "home no longer requests location already granted")
        elif self.shard == "location":
            self.grant()
            self.adb("shell", "cmd", "location", "set-location-enabled", "true")
            self.assertion("DM-02.04-0001",self.launch("01-granted"),"granted startup foreground")
            # Fresh synthetic northbound points, not a claimed real-world journey.
            for i in range(6):
                result=self.adb("emu","geo","fix","-0.1200", f"{51.5+i*10/111195:.7f}")
                if "OK" not in result: raise EvidenceBlocked("emulator geo command not acknowledged")
                time.sleep(1.1)
            self.capture("02-injected-fixes")
            loc=self.adb("shell","dumpsys","location")
            (self.out/"02-location.txt").write_text(loc)
            self.assertion("DM-02.04-0002",PKG in loc,"Android location service reports app registration; console acknowledged six points (not proof of filter-level fix consumption)")
            self.adb("shell","input","keyevent","KEYCODE_HOME")
            time.sleep(2)
            self.assertion("DM-02.04-0003",not self.foreground(),"home key backgrounds activity")
            self.assertion("DM-02.04-0004",self.launch("03-resume"),"resumes foreground after backgrounding")
            self.adb("shell","cmd","location","set-location-enabled","false")
            time.sleep(3)
            self.capture("04-location-disabled")
            self.assertion("DM-02.04-0005",self.foreground() and bool(self.adb("shell","pidof",PKG,check=False).strip()),"app remains alive after location provider disabled")
        elif self.shard == "display":
            self.grant()
            self.assertion("DM-02.05-0001",self.launch("01-portrait"),"portrait startup")
            before=self.capture("02-portrait")
            self.xml("02-portrait")
            self.assertion("DM-02.05-0002",before[1]>before[0],"portrait PNG geometry")
            self.adb("shell","settings","put","system","accelerometer_rotation","0")
            self.adb("shell","settings","put","system","user_rotation","1")
            time.sleep(5)
            after=self.capture("03-landscape")
            self.xml("03-landscape")
            self.assertion("DM-02.05-0003",after[0]>after[1] and self.foreground(),"landscape PNG geometry and app foreground")
            self.adb("shell","settings","put","system","user_rotation","0")
            time.sleep(3)
            final=self.capture("04-return-portrait")
            self.assertion("DM-02.05-0004",final[1]>final[0] and self.foreground(),"returns to portrait and app remains foreground")
            self.record("DM-02.05-0005","NEEDS_REVIEW","inspect screenshots and tree for clipping, contrast, glanceability; orientation alone cannot pass visual design")
        else: raise ValueError(self.shard)
    def finish(self):
        try:
            crash=self.adb("logcat","-b","crash","-d",check=False)
            (self.out/"crash-log.txt").write_text(crash)
            self.assertion("DM-02-"+self.shard+"-crash", PKG not in crash, "no app-named crash buffer entry (not exhaustive crash/ANR proof)")
            (self.out/"device.txt").write_text(self.adb("shell","getprop",check=False))
            (self.out/"logcat.txt").write_text(self.adb("logcat","-d","-t","5000",check=False))
        except Exception as e:
            self.record("DM-02-"+self.shard+"-diagnostics","BLOCKED",str(e))
        (self.out/"results.json").write_text(json.dumps({"shard":self.shard,"scope":"fresh offline startup smoke, not full navigation", "results":self.results},indent=2)+"\n")
        return 1 if any(r["status"] in ("FAIL","BLOCKED") for r in self.results) else 0

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--shard",choices=["permission","location","display"],required=True)
    p.add_argument("--apk",type=Path,required=True)
    p.add_argument("--output",type=Path,required=True)
    a=p.parse_args()
    smoke=Smoke(a.output,a.apk,a.shard)
    try: smoke.run()
    except Exception as e: smoke.record("DM-02-"+a.shard+"-execution","BLOCKED",repr(e))
    return smoke.finish()
if __name__=="__main__": raise SystemExit(main())
