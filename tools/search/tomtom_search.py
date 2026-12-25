#!/usr/bin/env python3
"""tomtom_search.py QUESTIONS.json OUT.tsv: the questions of score.py (--save) put to TomTom, answers as search_batch gives.

One request each. The answers are for marking in the private comparison only: OUT.tsv stays on the machine that ran it."""
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

BASE = os.environ.get("TOMTOM_BASE", "https://api.tomtom.com")
with open(sys.argv[2], "w") as out:
    for i, (test, words, car, *_) in enumerate(json.load(open(sys.argv[1]))):
        url = (f"{BASE}/search/2/search/{urllib.parse.quote(words, safe='')}.json?limit=10&countrySet=GB&typeahead=true&language=en-GB"
               f"&lat={car[0]:.5f}&lon={car[1]:.5f}&key={os.environ.get('TOMTOM_KEY', '').strip()}")
        t = time.time()
        for attempt in range(4):
            try:
                found = json.load(urllib.request.urlopen(url, timeout=30))["results"]
                break
            except urllib.error.HTTPError as e:   # never the address: the key is in it
                if e.code in (401, 403) or attempt == 3:
                    raise SystemExit(f"TomTom answered {e.code} at question {i}") from None
                time.sleep(2 ** attempt)
        out.write(f"{i}\tms\t{1000 * (time.time() - t):.0f}\n")
        for k, g in enumerate(found):
            name = g.get("poi", {}).get("name") or g["address"].get("streetName") or g["address"].get("freeformAddress", "")
            out.write(f"{i}\t{k + 1}\t{g['type']}\t0\t{g['position']['lat']}\t{g['position']['lon']}\t{name}\t\n")
        time.sleep(0.25)
