#pragma once
#include <algorithm>
#include "keypod_core.hpp"
#include "../../core/src/viet_tables.hpp"

namespace keypod {
// XRecord observes keys after delivery. Keep one edit from the physical
// suffix to the desired suffix until all available events have been read.
struct PendingEdit {
  int erase = 0;
  std::u32string suffix;

  void type(char ch, const KeyResult& result) {
    if (!erase && suffix.empty() && !result.handled) return;
    ++erase;
    if (!result.handled) {
      suffix.push_back(ch);
      return;
    }
    replace(result.backspace_count, result.text);
  }

  void backspace(const KeyResult& result) {
    // The application has already removed one physical character.
    --erase;
    if (result.handled) replace(result.backspace_count, result.text);
    else replace(1, {});
  }

  void replace(int count, const std::string& text) {
    int overlap = std::min(count, static_cast<int>(suffix.size()));
    suffix.resize(suffix.size() - overlap);
    erase += count - overlap;
    for (auto cp : tables::utf8_to_u32(text)) suffix.push_back(cp);
  }

  std::string text() const {
    std::string out;
    for (auto cp : suffix) tables::append_utf8(out, cp);
    return out;
  }
};
}  // namespace keypod
