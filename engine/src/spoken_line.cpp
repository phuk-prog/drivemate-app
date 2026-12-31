#include "dm/spoken_line.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace dm {
namespace {

constexpr int kStillClear = 15;  // two moves need this many

bool startsWith(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }

// Where the road begins that a move leads to: " onto the A6", " to stay on High Street".
size_t roadAt(const std::string& move) { return std::min(move.find(" onto "), move.find(" to stay on ")); }

// "the A1114", "the A1(M)": what the signs before a junction have on them.
bool isNumber(const std::string& s) {
  return startsWith(s, "the ") && s.size() > 5 && (s[4] == 'A' || s[4] == 'B' || s[4] == 'M') && std::isdigit(static_cast<unsigned char>(s[5])) && s.find(' ', 4) == std::string::npos;
}

// "onto London Road, the A1114": one of them. Before a roundabout the signs have the number; a turn has its name on the corner.
void oneName(std::string& move) {
  const size_t at = roadAt(move), comma = move.rfind(", the ");
  if (at == std::string::npos || comma == std::string::npos || comma < at || !isNumber(move.substr(comma + 2))) return;
  const size_t road = move[at + 1] == 'o' ? at + 6 : at + 12;
  if (move.find("exit") < at) move.erase(road, comma + 2 - road);
  else move.erase(comma);
}

// "towards the M60, Ring Road": the first will do, the sign has them all. But "the M1, the South" is not the M1, the North.
void onePlace(std::string& move) {
  const size_t at = move.find(" towards ");
  if (at == std::string::npos) return;
  const size_t comma = move.find(", ", at);
  if (comma == std::string::npos) return;
  if (move.compare(comma, 9, ", not the") == 0) return;
  for (const char* way : {", the North", ", the South", ", the East", ", the West"})
    if (move.compare(comma, std::string(way).size(), way) == 0) {
      move.erase(comma, 5);  // "the M1 South"
      return;
    }
  move.erase(comma, std::min(move.find(", ", comma + 2), move.size()) - comma);
}

}  // namespace

int wordsIn(const std::string& line) {
  int n = 0;
  bool in = false;
  for (char c : line) {
    const bool letter = c != ' ';
    n += letter && !in;
    in = letter;
  }
  return n;
}

std::string shortLine(const std::string& line) {
  if (wordsIn(line) <= kWordsInALine) return line;
  std::string head = line, tail, before;
  if (const size_t dot = head.find(". "); dot != std::string::npos) tail = head.substr(dot), head.erase(dot);
  if (startsWith(head, "In "))
    if (const size_t comma = head.find(", "); comma != std::string::npos) before = head.substr(0, comma + 2), head.erase(0, comma + 2);
  std::vector<std::string> moves;
  for (size_t at; (at = head.find(", then ")) != std::string::npos; head.erase(0, at + 7)) moves.push_back(head.substr(0, at));
  moves.push_back(head);
  const auto all = [&] {
    std::string s = before;
    for (size_t i = 0; i < moves.size(); ++i) s += (i ? ", then " : "") + moves[i];
    return s + tail;
  };
  const auto fits = [&](int most) { return wordsIn(all()) <= most; };
  for (std::string& m : moves) oneName(m);
  if (!before.empty() || moves.size() > 1 || !fits(kStillClear))
    for (std::string& m : moves) onePlace(m);
  if (fits(kWordsInALine)) return all();
  // Two moves: the road between them is only passed through. The one to end up on is what counts.
  for (size_t i = 0; i + 1 < moves.size() && !fits(kWordsInALine); ++i) moves[i].erase(std::min(roadAt(moves[i]), moves[i].size()));
  std::string& last = moves.back();
  const size_t road = roadAt(last);
  if (moves.size() > 1 && road == std::string::npos && !fits(kStillClear + 3)) last.erase(std::min(last.find(" towards "), last.size()));
  if (road == std::string::npos || fits(kWordsInALine)) return all();
  // The early call is about what to do and which lane; its road comes with the last one, and is on the card.
  // But a way off a fast road is found by its sign, and there can be another just before it: that keeps its road.
  if (!before.empty() && last.find("take the exit") == std::string::npos) last.erase(road);
  // Two moves and still long: the second one has a call of its own to come.
  if (moves.size() > 1 && !startsWith(moves.front(), "Go past") && !fits(kStillClear)) last.erase(std::min(roadAt(last), last.size()));
  return all();
}

}  // namespace dm
