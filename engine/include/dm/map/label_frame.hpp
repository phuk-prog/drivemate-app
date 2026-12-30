#pragma once
// A frame's labels and markers as plain numbers for the app, which draws them
// with its own text engine. A text goes over once and then by its number, so
// that a frame makes no strings.

#include <string>
#include <unordered_map>
#include <vector>

#include "dm/map/labels.hpp"
#include "dm/map/route_markers.hpp"

namespace dm::map {

class LabelFrame {
 public:
  static constexpr int kStride = 8;  // kind, x, y, angle, size, alpha, the text's number, curve (ScreenLabel::curve)

  // The labels, then the markers, most important last so that it is drawn on top.
  void fill(const std::vector<ScreenLabel>& labels, const std::vector<ScreenMarker>& marks);
  const std::vector<float>& data() const { return data_; }
  int count() const { return static_cast<int>(data_.size()) / kStride; }
  // The text of a number in data(); "" for one that is not in this frame.
  const std::string& text(int id) const;

 private:
  int idOf(const std::string& text);
  std::vector<float> data_;
  std::unordered_map<std::string, int> ids_;
  std::vector<const std::string*> texts_;  // number first_ + k: the keys of ids_
  int first_ = 0;
};

}  // namespace dm::map
