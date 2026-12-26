#!/usr/bin/env python3
"""A person's yes or no on the lanes lane_suspects.py lists. Only what a person has answered gets into the app.

lane_review.py page LIST.tsv OUT.html [--top 300]     a page to answer on, on a phone or a computer; it sends nothing
lane_review.py apply LIST.tsv ANSWERS.tsv             puts the answers in uk-lanes-reviewed.tsv and lanes-rejected.tsv
lane_review.py check                                  both files are in order (run by CI)
lane_review.py mark HOLDOUT.tsv ANSWERS.tsv           how right the map's lanes are at the places picked by chance
lane_review.py --selftest
"""
import argparse
import csv
import datetime
import json
import re
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REVIEWED = ROOT / "app/src/main/assets/roadside/uk-lanes-reviewed.tsv"
REJECTED = ROOT / "tools/roadside/lanes-rejected.tsv"
OLDER = ROOT / "app/src/main/assets/roadside/uk-lanes-checked.tsv"
VERSION = "# drivemate-lanes-reviewed 1"
ARROWS = ["left", "slight_left", "sharp_left", "through", "slight_right", "right", "sharp_right", "reverse", "merge_to_left", "merge_to_right", "none", "bus"]
# Only what may be used for a map that others can copy. Google, Bing, TomTom, HERE and the like do not allow it.
SOURCES = ["KartaView photo", "Mapillary photo", "Own photo", "Seen on the road", "National Highways open data"]
NOT_A_PERSON = re.compile(r"\b(claude|chatgpt|gpt|gemini|copilot|llm|ai|bot|agent|script|yolo|model|auto|automatic|computer|machine|robot|test|unknown|anon|nobody|none|n/a|reviewer)\b", re.I)
ANSWER = ["id", "verdict", "arrows", "source", "reference", "source_date", "reviewer", "reviewed_on", "map_arrows"]


def table(path):
    with open(path, newline="") as f:
        return list(csv.DictReader((line for line in f if not line.startswith("#")), delimiter="\t", quoting=csv.QUOTE_NONE))


def trouble_with(source, source_date, reviewer, reviewed_on):
    """What is wrong with where an answer comes from, or ""."""
    if not any(source == s or source.startswith(s + " ") for s in SOURCES):
        return f"source {source!r} is not one that may be used: {', '.join(SOURCES)}"
    if re.search(r"google|bing|tomtom|\bhere\b|apple|waze|street ?view", source, re.I):
        return f"source {source!r}: that company's pictures may not be used for the map"
    if source.split(" ")[-1] == "photo" and not source.startswith("Own"):
        return "which photo? Its number or address is needed"
    days = []
    for day in (source_date, reviewed_on):
        try:
            days.append(datetime.datetime.strptime(day, "%Y-%m-%d").date())
        except ValueError:
            return f"{day!r} is not a day (2026-12-26)"
    if days[0] > days[1] or days[1] > datetime.date.today() + datetime.timedelta(days=1):
        return "the days are in the wrong order"
    if len(reviewer.strip()) < 2 or not re.search(r"[A-Za-z]", reviewer) or NOT_A_PERSON.search(reviewer):
        return f"reviewer {reviewer!r} is not a person's name"
    return ""


def trouble_with_lanes(arrows):
    if arrows == "-":
        return ""
    lanes = arrows.split("|")
    if not 1 <= len(lanes) <= 10:
        return f"{len(lanes)} lanes"
    for a in (a for lane in lanes for a in lane.split(";")):
        if a not in ARROWS:
            return f"no such arrow: {a!r}"
    return ""


def lines(path):
    return [line.split("\t") for line in Path(path).read_text().splitlines() if line and not line.startswith("#")]


def check(reviewed=REVIEWED, rejected=REJECTED, older=OLDER):
    """Everything wrong with the two files."""
    bad, seen = [], set()
    for path, letter in ((reviewed, "A"), (rejected, "R")):
        text = Path(path).read_text()
        if text.strip() and text.splitlines()[0] != VERSION:   # empty is fine: nobody has looked yet
            bad.append(f"{Path(path).name}: the first line is not {VERSION!r}")
        for f in lines(path):
            name = f"{Path(path).name}, way {f[1] if len(f) > 1 else '?'}"
            if len(f) != 11 or f[0] != letter or not all(v.strip() for v in f):
                bad.append(f"{name}: not {letter} and ten columns")
                continue
            _, way, first, last, side, was, now, source, day, who, when = f
            what = trouble_with(source, day, who, when)
            if not all(v.isdigit() for v in (way, first, last)):
                what = what or "a number is not a number"
            if side == "count":
                what = what or ("" if now.isdigit() and 1 <= int(now) <= 10 and (was == "-" or was.isdigit()) else "a lane count is wrong")
            elif side in ("one", "forward", "backward"):
                what = what or trouble_with_lanes(now)
            else:
                what = what or f"side {side!r}"
            if (letter == "A") == (was == now):
                what = what or "was and now do not fit the file"
            if (way, side) in seen:
                what = what or "there twice"
            seen.add((way, side))
            if what:
                bad.append(f"{name}: {what}")
    ways = {w for w, _ in seen}
    bad += [f"way {f[1]} has been checked by a person: take its line out of {Path(older).name}" for f in lines(older) if f[1] in ways]
    return bad


def apply(rows, answers, reviewed=REVIEWED, rejected=REJECTED):
    """Adds the answers to the files. An answer to a road the list does not have, or with something missing, stops it all."""
    by_id, add, gone = {r["id"]: r for r in rows}, {reviewed: [], rejected: []}, set()
    for a in answers:
        r = by_id.get(a["id"])
        if r is None:
            raise SystemExit(f"{a['id']} is not in the list")
        if r["kinds"].startswith("hold-out"):
            raise SystemExit(f"{a['id']} is one of the places picked by chance: use mark. Putting those right would spoil the measure")
        if a["map_arrows"] != r["map_arrows"]:
            raise SystemExit(f"{a['id']}: the list has changed since it was answered")
        source = f"{a['source']} {a['reference']}".strip()
        now = r["map_arrows"] if a["verdict"] == "map is right" else a["arrows"]
        what = trouble_with(source, a["source_date"], a["reviewer"], a["reviewed_on"]) or (trouble_with_lanes(now) if a["verdict"] != "map is right" else "")
        if a["verdict"] not in ("map is right", "put right"):
            what = what or f"verdict {a['verdict']!r}"
        if what:
            raise SystemExit(f"{a['id']}: {what}")
        def line(side, was, new):
            return "\t".join(["R" if was == new else "A", r["way"], r["first"], r["last"], side, was, new, source, a["source_date"], a["reviewer"].strip(), a["reviewed_on"]])
        gone.add((r["way"], r["side"]))
        path = rejected if now == r["map_arrows"] else reviewed
        add[path].append(line(r["side"], r["map_arrows"], now))
        n = str(now.count("|") + 1)
        if path is reviewed and r["side"] == "one" and r["map_arrows"] == "-" and now != "-" and r["lanes"] != n:
            gone.add((r["way"], "count"))
            add[path].append(line("count", r["lanes"] or "-", n))
    for path, new in add.items():
        text = Path(path).read_text().splitlines() or [VERSION]
        keep = [t for t in text if t.startswith("#") or (t.split("\t")[1], t.split("\t")[4]) not in gone]
        Path(path).write_text("\n".join(keep + new) + "\n")
    return {Path(p).name: len(v) for p, v in add.items()}


def mark(rows, answers):
    by_id, n = {r["id"]: r for r in rows}, Counter()
    plain = lambda v: [sorted(a or "none" for a in lane.split(";")) for lane in v.split("|")] if set(v) - {"|"} and v != "-" and set(re.split(r"[|;]", v)) - {"none", ""} else []
    for a in answers:
        r = by_id.get(a["id"])
        if r is None:
            raise SystemExit(f"{a['id']} is not in the list")
        what = trouble_with(f"{a['source']} {a['reference']}".strip(), a["source_date"], a["reviewer"], a["reviewed_on"])
        if what:
            raise SystemExit(f"{a['id']}: {what}")
        ours = plain(r["map_arrows"])
        true = ours if a["verdict"] == "map is right" else plain(a["arrows"])
        n["right" if ours == true else "missing" if not ours else "shown but not there" if not true else "wrong"] += 1
    return n


PAGE = """<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Lanes to check</title><style>
:root{color-scheme:light dark}body{font:17px/1.4 system-ui,sans-serif;margin:0 auto;max-width:640px;padding:12px}
header{position:sticky;top:0;background:Canvas;padding:8px 0;border-bottom:1px solid #8888;z-index:1}
input,select,button{font:inherit;padding:10px;min-height:46px;box-sizing:border-box}input,select{width:100%}
article{border:1px solid #8888;border-radius:10px;padding:12px;margin:12px 0}article.done{border-color:#2a8a4a;border-width:3px}
h2{font-size:18px;margin:0}.lanes{display:flex;gap:4px;margin:8px 0;overflow-x:auto}.lane{border:1px solid #8888;border-radius:6px;min-width:44px;padding:8px 4px;text-align:center;font-size:20px}
.pick button{min-width:46px;padding:6px}.pick button[aria-pressed=true]{background:#1a5fb4;color:#fff}.row{display:flex;gap:8px;flex-wrap:wrap;margin:8px 0}.small{font-size:14px;opacity:.8}
</style><header><label>Your name <input id="who" autocomplete="name"></label>
<div class="row"><button id="save">Save my answers</button><span id="n" class="small"></span></div></header>
<p>Look at what is painted on the road, then answer. Nothing is changed in the app until your saved answers are put in. If you cannot see it, leave it.
Do not use Google, Bing, Waze or any sat nav: their pictures may not be used for our map.</p><main></main>
<p class="small">Map data &copy; OpenStreetMap contributors, ODbL 1.0.</p><script>
const ROWS=__ROWS__,SOURCES=__SOURCES__,ARROWS=__ARROWS__;
const SIGN={left:"\\u2190",slight_left:"\\u2196",sharp_left:"\\u2199",through:"\\u2191",slight_right:"\\u2197",right:"\\u2192",sharp_right:"\\u2198",reverse:"\\u21b7",merge_to_left:"\\u2190 merge",merge_to_right:"merge \\u2192",none:"no arrow",bus:"BUS","":"no arrow"};
const KEY="lane-review-1";let kept={};try{kept=JSON.parse(localStorage.getItem(KEY)||"{}")}catch(e){}
const el=(tag,props={},...kids)=>{const e=Object.assign(document.createElement(tag),props);e.append(...kids);return e};
const draw=v=>{const d=el("div",{className:"lanes"});if(v==="-")d.append("None on the map");else v.split("|").forEach(l=>d.append(el("div",{className:"lane"},l.split(";").map(a=>SIGN[a]||a).join(" "))));return d};
const today=()=>{const d=new Date();return [d.getFullYear(),d.getMonth()+1,d.getDate()].map(x=>String(x).padStart(2,"0")).join("-")};
const who=document.getElementById("who");who.value=kept.who||"";who.oninput=()=>{kept.who=who.value;keep()};
const answers=kept.answers=kept.answers||{};
function keep(){try{localStorage.setItem(KEY,JSON.stringify(kept))}catch(e){}document.getElementById("n").textContent=Object.values(answers).filter(a=>a.verdict).length+" answered of "+ROWS.length}
const main=document.querySelector("main");
for(const r of ROWS){
 const old=answers[r.id];const a=old&&old.map_arrows===r.map_arrows?old:{map_arrows:r.map_arrows,verdict:"",lanes:null,source:"",reference:"",source_date:""};
 const card=el("article"),edit=el("div");
 const paint=()=>{card.className=a.verdict?"done":"";yes.setAttribute("aria-pressed",a.verdict==="map is right");no.setAttribute("aria-pressed",a.verdict==="put right");
  edit.replaceChildren();if(a.verdict==="put right"){
   edit.append(el("p",{},"Tap the arrows of each lane, from the left:"));
   a.lanes.forEach((lane,i)=>{const row=el("div",{className:"row pick"},"Lane "+(i+1));
    for(const k of ARROWS){const b=el("button",{textContent:SIGN[k],title:k,onclick:()=>{const at=lane.indexOf(k);if(at>=0)lane.splice(at,1);else if(k==="none"||k==="bus")lane.splice(0,9,k);else{for(const x of["none","bus"])if(lane.includes(x))lane.splice(lane.indexOf(x),1);lane.push(k)}set()}});b.setAttribute("aria-label",k.replaceAll("_"," "));b.setAttribute("aria-pressed",lane.includes(k));row.append(b)}
    edit.append(row)});
   edit.append(el("div",{className:"row"},el("button",{textContent:"One more lane",onclick:()=>{if(a.lanes.length<10)a.lanes.push([]);set()}}),el("button",{textContent:"One fewer",onclick:()=>{a.lanes.pop();set()}})),el("p",{className:"small"},"No lanes at all here means: nothing is painted."));}
  if(a.verdict){const s=el("select",{onchange:()=>{a.source=s.value;set()}},el("option",{value:""},"How do you know?"),...SOURCES.map(x=>el("option",{value:x},x)));s.value=a.source;
   const ref=el("input",{placeholder:"Photo number or address",value:a.reference,oninput:()=>{a.reference=ref.value;set(1)}});
   const day=el("input",{type:"date",value:a.source_date,max:today(),onchange:()=>{a.source_date=day.value;set(1)}});
   edit.append(s,ref,el("label",{},"Day of the photo, or when you were there",day))}};
 const set=quiet=>{a.reviewed_on=today();answers[r.id]=a;keep();if(!quiet)paint()};
 const pick=v=>()=>{a.verdict=a.verdict===v?"":v;if(v==="put right"&&!a.lanes)a.lanes=r.map_arrows==="-"?Array.from({length:+r.lanes||2},()=>[]):r.map_arrows.split("|").map(l=>l.split(";").map(x=>x||"none"));set()};
 const yes=el("button",{textContent:"The map is right",onclick:pick("map is right")}),no=el("button",{textContent:"Put it right",onclick:pick("put right")});
 const link=(t,u)=>el("a",{href:u,target:"_blank",rel:"noopener noreferrer"},t);
 card.append(el("h2",{},(r.road||"Road with no name")+" ("+r.class.replace("_link"," slip road")+")"),el("p",{},r.kinds+": "+r.detail),
  el("p",{className:"small"},r.side==="one"?"One-way road, at its far end":"The side that goes "+(r.side==="forward"?"with":"against")+" the way it was drawn, at the place below"),
  draw(r.map_arrows));
 if(r.guess)card.append(el("p",{className:"small"},"A guess, not checked ("+r.guess_by+"):"),draw(r.guess));
 card.append(el("div",{className:"row"},link("Map","https://www.openstreetmap.org/way/"+r.way+"#map=19/"+r.lat+"/"+r.lon),link("KartaView photos","https://kartaview.org/map/@"+r.lat+","+r.lon+",18z"),link("Mapillary photos","https://www.mapillary.com/app/?lat="+r.lat+"&lng="+r.lon+"&z=18")),el("div",{className:"row"},yes,no),edit);
 paint();main.append(card)}
keep();
document.getElementById("save").onclick=()=>{if(who.value.trim().length<2){alert("Put your name in first");who.focus();return}
 const clean=v=>String(v).replace(/\\s+/g," ").trim(),out=[__COLUMNS__.join("\\t")],half=[];
 for(const r of ROWS){const a=answers[r.id];if(!a||!a.verdict||a.map_arrows!==r.map_arrows)continue;
  if(!a.source||!a.source_date||(/^(KartaView|Mapillary)/.test(a.source)&&!a.reference)){half.push(r.road||r.id);continue}
  const lanes=a.verdict==="put right"?(a.lanes.length?a.lanes.map(l=>l.length?l.join(";"):"none").join("|"):"-"):r.map_arrows;
  out.push([r.id,a.verdict,lanes,a.source,a.reference,a.source_date,who.value,a.reviewed_on,r.map_arrows].map(clean).join("\\t"))}
 if(half.length)alert("Left out, as how you know or the day is missing: "+half.join(", "));
 const link=el("a",{href:URL.createObjectURL(new Blob([out.join("\\n")+"\\n"],{type:"text/tab-separated-values"})),download:"lane-answers.tsv"});document.body.append(link);link.click();link.remove()};
</script></html>
"""


def page(rows, out):
    data = lambda v: json.dumps(v).replace("<", "\\u003c")
    Path(out).write_text(PAGE.replace("__ROWS__", data(rows)).replace("__SOURCES__", data(SOURCES)).replace("__ARROWS__", data(ARROWS)).replace("__COLUMNS__", data(ANSWER)))


def selftest():
    row = {"id": "5:one", "kinds": "important junction with none", "way": "5", "side": "one", "first": "1", "last": "2", "lanes": "2", "map_arrows": "-"}
    held = {**row, "id": "6:one", "way": "6", "kinds": "hold-out: lights", "map_arrows": "left|right"}
    good = {"id": "5:one", "verdict": "put right", "arrows": "left|through;right", "source": "KartaView photo", "reference": "123", "source_date": "2026-06-28",
            "reviewer": "Jo Example", "reviewed_on": "2026-12-20", "map_arrows": "-"}
    with tempfile.TemporaryDirectory() as d:
        a, r, old = Path(d, "a"), Path(d, "r"), Path(d, "old")
        def fresh():
            a.write_text(VERSION + "\n"), r.write_text(VERSION + "\n"), old.write_text("# none\n")
        def refused(**change):
            fresh()
            try:
                apply([row, held], [{**good, **change}], a, r)
            except SystemExit:
                assert a.read_text() == VERSION + "\n", "part of a refused answer was written"
                return True
        a.write_text(""), r.write_text(""), old.write_text("")
        assert not check(a, r, old), "an empty file is in order"
        fresh()
        assert apply([row], [good], a, r) == {"a": 1, "r": 0} and not check(a, r, old)
        assert a.read_text().splitlines()[1] == "A\t5\t1\t2\tone\t-\tleft|through;right\tKartaView photo 123\t2026-06-28\tJo Example\t2026-12-20"
        apply([row], [good], a, r)
        assert len(a.read_text().splitlines()) == 2, "answered again: once in the file"
        apply([row], [{**good, "arrows": "left|through|right"}], a, r)
        assert "\tcount\t2\t3\t" in a.read_text() and not check(a, r, old)
        old.write_text("O\t5\tleft|right\n")
        assert check(a, r, old), "in two files at once"
        fresh()
        assert apply([row], [{**good, "verdict": "map is right"}], a, r) == {"a": 0, "r": 1} and not check(a, r, old)
        for change in ({"reviewer": ""}, {"reviewer": "Claude"}, {"reviewer": "AI"}, {"source": "Google Street View"}, {"source": "KartaView photo", "reference": ""}, {"reference": "from Google"},
                       {"source_date": ""}, {"source_date": "2027-01-01"}, {"reviewed_on": "today"}, {"verdict": ""}, {"arrows": "left|sideways"}, {"map_arrows": "left"}, {"id": "9:one"}, {"id": "6:one"}):
            assert refused(**change), change
        a.write_text(VERSION + "\nA\t5\t1\t2\tone\t-\tleft|right\tKartaView photo 1\t2026-06-28\t \t2026-12-20\n")
        assert check(a, r, old), "a line without a reviewer"
        page([{**row, "road": "</script>"}], Path(d, "p"))
        assert "__" not in Path(d, "p").read_text().replace("__proto__", "") and Path(d, "p").read_text().count("</script>") == 1
    answer = {**good, "id": "6:one"}
    assert mark([held], [{**answer, "verdict": "map is right"}, {**answer, "arrows": "right;left|right"}, {**answer, "arrows": "-"}]) == {"right": 1, "wrong": 1, "shown but not there": 1}
    print("lane_review: rules hold")


def main():
    if "--selftest" in sys.argv:
        return selftest()
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=["page", "apply", "check", "mark"])
    p.add_argument("files", nargs="*")
    p.add_argument("--top", type=int, default=300)
    a = p.parse_args()
    if a.what == "page":
        page(table(a.files[0])[:a.top], a.files[1])
    elif a.what == "apply":
        print(apply(table(a.files[0]), table(a.files[1])))
    elif a.what == "mark":
        n = mark(table(a.files[0]), table(a.files[1]))
        total = sum(n.values())
        print(f"{total} places looked at by a person. Right: {n['right']} ({100 * n['right'] / max(1, total):.1f}%). " + ", ".join(f"{k}: {n[k]}" for k in ("wrong", "missing", "shown but not there")))
        print("At least 200 are needed, with 92% right." if total < 200 else "")
    if a.what in ("apply", "check"):
        bad = check()
        print("\n".join(bad) or f"{len(lines(REVIEWED))} put right and {len(lines(REJECTED))} left as they are, all by a person, with a source and a day")
        return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
