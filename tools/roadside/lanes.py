#!/usr/bin/env python3
"""lanes.py UK.osm.pbf OUT.tsv: turn lanes on two-way roads, with the node at each end of the road.

The road details file has these tags but not which way the road was drawn, so it cannot say which
arrows face the driver. With the end nodes the engine can: "forward" lanes lead to the last node,
"backward" lanes to the first. Needs pyosmium. Lines out:
  L  way  first_node  last_node  forward  backward      ("-" when that way has none)
"""
import sys

import osmium


def main(src, out):
    n = 0
    f = osmium.FileProcessor(src, osmium.osm.WAY).with_filter(osmium.filter.KeyFilter("turn:lanes:forward", "turn:lanes:backward"))
    with open(out, "w") as o:
        o.write("# Turn lanes on two-way roads, (c) OpenStreetMap contributors, ODbL 1.0. Built by tools/roadside/lanes.py.\n")
        for w in f:
            if "highway" not in w.tags or w.tags.get("oneway") in ("yes", "1", "-1") or len(w.nodes) < 2:
                continue
            clean = [(w.tags.get(k) or "-").replace("\t", " ") for k in ("turn:lanes:forward", "turn:lanes:backward")]
            o.write(f"L\t{w.id}\t{w.nodes[0].ref}\t{w.nodes[-1].ref}\t{clean[0]}\t{clean[1]}\n")
            n += 1
    print(n, "two-way roads with turn lanes")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
