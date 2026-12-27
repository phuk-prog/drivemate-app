#!/usr/bin/env python3
"""heap.py BEFORE AFTER APK LIB: who asked for the memory that the second native heap dump has more of."""
import collections, glob, os, re, struct, subprocess, sys, zipfile
def read(p):
    blocks, maps, inmaps = collections.Counter(), [], False
    for l in open(p, errors="replace"):
        if l.startswith("MAPS"): inmaps = True; continue
        if inmaps:
            m = re.match(r"([0-9a-f]+)-([0-9a-f]+) (\S+) ([0-9a-f]+) \S+ \d+\s*(.*)", l)
            if m: maps.append((int(m[1], 16), int(m[2], 16), int(m[4], 16), m[5]))
        else:
            m = re.match(r"z (\d+)\s+sz\s+(\d+)\s+num\s+(\d+)\s+bt (.*)", l)
            if m: blocks[tuple(m[4].split())] += int(m[2]) * int(m[3])
    return blocks, maps
a, _ = read(sys.argv[1]); b, maps = read(sys.argv[2])
print("T\tHEAP\tbefore %.1f MB, after %.1f MB" % (sum(a.values()) / 1e6, sum(b.values()) / 1e6))
z = zipfile.ZipFile(sys.argv[3]); apk = open(sys.argv[3], "rb"); libs = []
for i in z.infolist():
    if i.filename.endswith(".so"):
        apk.seek(i.header_offset + 26); n, e = struct.unpack("<HH", apk.read(4)); libs.append((i.header_offset + 30 + n + e, i.file_size, i.filename))
sym = (glob.glob(os.environ.get("ANDROID_HOME", "") + "/ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-symbolizer") + ["llvm-symbolizer"])[0]
def name(x):
    x = int(x, 16)
    for s, e, off, path in maps:
        if s <= x < e:
            o = x - s + off
            if path.endswith(".apk"):
                for at, size, lib in libs:
                    if at <= o < at + size:
                        if "drivemate_jni" in lib and sys.argv[4]:
                            r = subprocess.run([sym, "--obj=" + sys.argv[4], "--functions=short", "--no-inlines", hex(vaddr(o - at))], capture_output=True, text=True).stdout.split("\n")
                            return r[0][:70] + " " + os.path.basename(r[1] if len(r) > 1 else "")
                        return lib + "+" + hex(o - at)
            return os.path.basename(path) + "+" + hex(o)
    return hex(x)
segs = []
if len(sys.argv) > 4 and sys.argv[4]:
    for l in subprocess.run(["readelf", "-lW", sys.argv[4]], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s+LOAD\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+\S+\s+(0x[0-9a-f]+)", l)
        if m: segs.append([int(v, 16) for v in m.groups()])
def vaddr(o):
    for off, v, size in segs:
        if off <= o < off + size: return o - off + v
    return o
more = collections.Counter({k: v - a.get(k, 0) for k, v in b.items()})
for bt, v in more.most_common(14):
    print("T\tHEAP\t%.2f MB more: %s" % (v / 1e6, " < ".join(name(x) for x in bt[:14])))
