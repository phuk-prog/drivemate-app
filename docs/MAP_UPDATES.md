# Map updates

The maps are rebuilt on Mondays, Wednesdays and Fridays in Drivemate-map (`tools/updates/README.md` there). A phone fetches only what changed.

- **When:** while the app is open, on Wi-Fi, every six hours at most; or "Check for updates" in Settings. Never during a
  drive: a drive stops it, and it carries on afterwards with what it already has.
- **What:** the routing data, with its cameras and lanes, and the detailed regions that are on this phone.
- **Search:** a whole file, about once a month, on Wi-Fi only (`search-latest/search.json`, made by the Search data job). The one before works until it is there.
- **How** (`engine/src/data_delta.cpp`): a delta says which parts of the new file are in the old one, and holds the rest.
  Roads are matched by what they are, not by their number, because one new road renumbers every road after it. Map
  squares are patched inside their compression, so `gzip_same.cpp` packs them again: it gives the same bytes on every
  device, which Android's own zlib does not promise. **Never change its output**: phones and the map builder must agree
  (`gzip_is_readable_and_never_changes`).
- **Safety:** the new file must match the published SHA-256 before it replaces the old one. A damaged or stopped update
  leaves the map as it was.
- **Asking first:** a phone whose map no delta leads from (older than ten weeks, or the release 5 data in format 3) needs
  the whole file. The app says how big it is and waits for the button.

Measured on one real week in December 2026:

| | Whole file | Update |
|---|---|---|
| North West England, pictures | 245 MB | 0.7 MB |
| London, pictures | 128 MB | 0.5 MB |
| Route network, 53.0 to 54.0 N, 3.2 to 1.8 W (a sixth of UK roads) | 84 MB | 1.4 MB |
| Names, limits and lanes, same area | 22 MB unpacked | 0.03 MB |

By hand: `dm_data_delta make OLD NEW OUT.delta`, `apply OLD IN.delta NEW`, `pack IN.pmtiles OUT.pmtiles`.

## Keeping them right

- **Watched from outside:** `.github/workflows/map-watch.yml` here reads the published maps every day as a phone would,
  and raises an issue when they are over ten days old, missing or cut short. The map job has its own alarms.
- **On the phone:** Settings says so when the newest map there is is over two weeks old.
- **"Something wrong on the map?"** in Settings saves the place and what is wrong, on the phone only, when parked. "Send"
  opens the share sheet. Check each against photos or on the spot, then correct it in OpenStreetMap: the next
  build brings it to every phone.
