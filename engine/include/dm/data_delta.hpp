#pragma once
// Small updates for the routing files and map packs. A new week's routing core is 2 GB, but
// nearly all of it is the week before's with other numbers: a road added in
// Cornwall moves the number of every road after it. A delta says which roads
// are the same, and holds only what is not; the phone puts the new file
// together from the old one and the delta. The result is the published file
// byte for byte, so its SHA-256 can be checked.

#include <functional>
#include <string>

namespace dm {

// Writes the difference between two routing cores (DMCORE04) or two road
// details files (DMWAYS02) or two map packs (PMTiles). Throws RoutingError when a file cannot be used.
void makeDelta(const std::string& oldPath, const std::string& newPath, const std::string& deltaPath);

// Writes a map pack again with DriveMate's own compression, which is the same on
// every device, so that a delta can lead to it. The new file of a map pack's
// delta must be one of these; the old one need not be.
// `slim`: also leaves out what the app never looks at (map/slim.hpp).
void rewritePack(const std::string& from, const std::string& to, bool slim = false);

// Builds the new file from the old one. `progress` gets 0..1 and returns false
// to stop (the unfinished file is removed). Throws RoutingError when the delta
// is damaged or is for another file.
bool applyDelta(const std::string& oldPath, const std::string& deltaPath, const std::string& newPath,
                const std::function<bool(double)>& progress = {});

}  // namespace dm
