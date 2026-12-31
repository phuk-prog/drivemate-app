#pragma once
// How long a line may be. What is heard while driving has to be taken in at once: a line has at most two moves with one road between them, and a
// dozen words where that is possible. What goes first is what the driver sees anyway, on the card or on the sign.

#include <string>

namespace dm {

constexpr int kWordsInALine = 12;

int wordsIn(const std::string& line);

// The line in at most kWordsInALine words, or as near to it as it stays clear what to do. A line that is short enough is not touched.
std::string shortLine(const std::string& line);

}  // namespace dm
