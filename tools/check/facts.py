#!/usr/bin/env python3
"""facts.py [YYYY-MM-DD]: are the facts from outside that the app holds (facts.tsv) still in it as they were looked up, and looked up lately?

One that has changed in the app is an error: look at its source, then put facts.tsv right. One that is old is only said, not an error."""
import datetime
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
today = datetime.date.fromisoformat(sys.argv[1]) if len(sys.argv) > 1 else datetime.date.today()
wrong = due = n = 0
for line in open(os.path.join(HERE, "facts.tsv"), encoding="utf-8"):
    if not line.strip() or line[0] == "#":
        continue
    what, file, words, source, day, days = line.rstrip("\n").split("\t")
    n += 1
    path = os.path.join(HERE, "..", "..", file)
    age = (today - datetime.date.fromisoformat(day)).days
    if not os.path.exists(path) or words not in open(path, encoding="utf-8").read():
        wrong += 1
        print(f"CHANGED  {what}: \"{words}\" is not in {file} any more. Look at {source}")
    elif age > int(days):
        due += 1
        print(f"OLD      {what}: looked up {age} days ago. Look again at {source}")
print(f"{n} facts: {wrong} changed in the app, {due} due to be looked up again")
sys.exit(wrong > 0)
