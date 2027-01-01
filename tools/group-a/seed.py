"""Group A: download and verify current pinned data; no trajectory or historical data."""
import gzip, hashlib, itertools, json, math, pathlib, shutil, subprocess, urllib.request
P = pathlib.Path
E = P("evidence"); E.mkdir(exist_ok=True)
pins = json.loads(P("data-versions.json").read_text())
seed = P("build/single-seed")
corepin = pins["routing_core"]
core = seed / "routing" / corepin["release"]
subprocess.run(["python3","tools/routing/fetch_core.py",str(core)],check=True)
(core/"installed.txt").write_text(corepin["manifest_sha256"])
searchpin = pins["search"]
search = seed/"search"/searchpin["release"]
search.mkdir(parents=True,exist_ok=True)
gz = search/"uk.dmsearch.gz"
url = f"https://github.com/{searchpin['repo']}/releases/download/{searchpin['release']}/uk.dmsearch.gz"
with urllib.request.urlopen(url,timeout=300) as src, gz.open("wb") as out: shutil.copyfileobj(src,out)
def sha(p):
    with p.open("rb") as f: return hashlib.file_digest(f,"sha256").hexdigest()
assert sha(gz)==searchpin["gz_sha256"]
raw=search/"uk.dmsearch"
with gzip.open(gz,"rb") as src,raw.open("wb") as out: shutil.copyfileobj(src,out)
assert sha(raw)==searchpin["raw_sha256"]
(search/"installed.txt").write_text(searchpin["raw_sha256"])
gz.unlink()
# Milton Keynes is in South East England. The detail pack is from the same pinned
# release as the built-in overview; its GitHub release asset SHA was verified.
maps=seed/"maps"
maps.mkdir(exist_ok=True)
detail=maps/"south-east-england.pmtiles"
with urllib.request.urlopen(f"https://github.com/{pins['overview_map']['repo']}/releases/download/{pins['overview_map']['release']}/{detail.name}",timeout=300) as src, detail.open("wb") as out:
    shutil.copyfileobj(src,out)
assert sha(detail)=="2e143f68ae6441004e7ce91877ddade73373ea080ade9a88fdddd5bae6cc296e"

print("Pinned routing, search and detail data verified for stationary benchmark.")
