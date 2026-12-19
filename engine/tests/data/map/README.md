# Real map fixture

One Bristol tile, z14/8074/5452, read with byte-range requests from the existing
`tiles-20261215T1034Z/england.pmtiles` release. No whole-country download is needed
in CI. `bristol.mvt` is the decompressed tile; `bristol.pmtiles` wraps those same
bytes in a small one-tile archive for Android offline rendering checks.

`bristol.json` records the source archive identity and extracted tile digest.
The tile fixture digest is measured from the extracted bytes; the range response
is not a verification of the whole archive hash.

Map data © OpenStreetMap contributors, ODbL 1.0:
https://www.openstreetmap.org/copyright
https://opendatacommons.org/licenses/odbl/1-0/

These fixtures supply display geometry only, never routing or acceptance evidence
for legal restrictions or navigation safety.
