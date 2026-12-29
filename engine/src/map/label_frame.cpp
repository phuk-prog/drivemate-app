#include "dm/map/label_frame.hpp"

namespace dm::map {

void LabelFrame::fill(const std::vector<ScreenLabel>& labels, const std::vector<ScreenMarker>& marks) {
  // Thousands of names on: forget them and go on counting, so that an old number never means something else. (A float holds
  // whole numbers to 16 million.)
  if (texts_.size() > 3000) {
    first_ = first_ > 16000000 ? 0 : first_ + static_cast<int>(texts_.size());
    texts_.clear();
    ids_.clear();
  }
  data_.clear();
  auto put = [&](int kind, float x, float y, float angle, float size, float alpha, const std::string& text, float curve) {
    for (const float f : {static_cast<float>(kind), x, y, angle, size, alpha, static_cast<float>(idOf(text)), curve}) data_.push_back(f);
  };
  for (const ScreenLabel& l : labels) put(static_cast<int>(l.kind), l.x, l.y, l.angle, l.size, l.alpha, l.text, l.curve);
  for (auto m = marks.rbegin(); m != marks.rend(); ++m) put(static_cast<int>(m->kind), m->x, m->y, 0.0f, m->size, m->alpha, m->text, 0.0f);
}

int LabelFrame::idOf(const std::string& text) {
  const auto it = ids_.find(text);
  if (it != ids_.end()) return it->second;
  const int id = first_ + static_cast<int>(texts_.size());
  texts_.push_back(&ids_.emplace(text, id).first->first);
  return id;
}

const std::string& LabelFrame::text(int id) const {
  static const std::string none;
  const size_t k = static_cast<size_t>(id - first_);
  return id >= first_ && k < texts_.size() ? *texts_[k] : none;
}

}  // namespace dm::map
