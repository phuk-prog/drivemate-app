#pragma once
// A map tile without what the app never looks at: layers and properties that nothing draws, names given twice, and the overhead of
// features that are drawn alike being held one by one. Every shape and label drawn stays, to the last coordinate.

#include <string>

namespace dm::map {

// The tile (not compressed) again, smaller. Throws std::runtime_error when it is damaged.
std::string slimTile(const std::string& bytes);

}  // namespace dm::map
