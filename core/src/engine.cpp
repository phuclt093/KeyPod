#include "keypod_core.hpp"
#include "viet_tables.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <utility>

namespace keypod {

namespace {

inline char to_lower_ascii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool is_alpha_ascii(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

inline bool is_digit_ascii(char c) {
  return c >= '0' && c <= '9';
}

inline bool is_url_or_ident_prefix(char c) {
  // Ký tự phân tách ĐỨNG TRƯỚC từ thuộc tên miền, URL, email, đường dẫn hoặc định danh (vd: .vn, /vn, user@vn, a_vn)
  return c == '.' || c == '/' || c == '\\' || c == '@' || c == '-' || c == '_' || c == ':';
}

inline bool is_url_or_ident_suffix(char c) {
  // Ký tự phân tách ĐỨNG SAU từ chỉ xuất hiện trong URL/đường dẫn/email/code (không chặn '.' kết thúc câu như "tphcm.")
  return c == '/' || c == '\\' || c == '@' || c == '-' || c == '_' || c == ':';
}

inline bool is_word_break_char(char c) {
  // Các ký tự kết thúc từ (không phải chữ cái/số khi VNI dùng số 0-9)
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
         c == '.' || c == ',' || c == ';' || c == ':' ||
         c == '!' || c == '?' || c == '(' || c == ')' ||
         c == '[' || c == ']' || c == '{' || c == '}' ||
         c == '"' || c == '\'' || c == '/' || c == '\\' ||
         c == '-' || c == '_' || c == '=' || c == '+' ||
         c == '<' || c == '>' || c == '@' || c == '#' ||
         c == '$' || c == '%' || c == '^' || c == '&' ||
         c == '*' || c == '|' || c == '~' || c == '`';
}

std::string vowel_token(char base, uint8_t mod) {
  switch (base) {
    case 'a': return mod == 2 ? "aw" : (mod == 1 ? "aa" : "a");
    case 'e': return mod == 1 ? "ee" : "e";
    case 'i': return "i";
    case 'o': return mod == 1 ? "oo" : (mod == 3 ? "ow" : "o");
    case 'u': return mod == 3 ? "uw" : "u";
    case 'y': return "y";
    default: return "";
  }
}

// Keep a numeric prefix in the rendered text and macro key, but exclude
// it from spelling checks for lowercase words. Leave short IDs like 2a1 alone.
template <typename LetterVec>
int word_start(const LetterVec& letters) {
  int first = 0;
  const int n = static_cast<int>(letters.size());
  while (first < n && is_digit_ascii(letters[first].base)) ++first;
  if (!first || n - first < 2) return 0;
  for (int i = first; i < n; ++i) {
    if (letters[i].upper || !is_alpha_ascii(letters[i].base)) return 0;
  }
  return first;
}

// Trả về (v_start, v_end) — nửa khoảng [v_start, v_end) của cụm nguyên âm chính trong từ.
// Xử lý chuẩn: "qu" + nguyên âm → u thuộc phụ âm đầu; "gi" + nguyên âm → i thuộc phụ âm đầu.
template <typename LetterVec>
std::pair<int, int> find_vowel_span(const LetterVec& letters) {
  int n = static_cast<int>(letters.size());
  int i = 0;
  // Bỏ qua phụ âm đầu
  while (i < n && !tables::is_vowel_base(letters[i].base)) ++i;
  if (i >= n) return {n, n};

  // Trường hợp 'q' + 'u' + nguyên âm khác (vd: qua, quy, quơ, quốc, quên, quý)
  if (i > 0 && letters[i - 1].base == 'q' && letters[i].base == 'u' &&
      letters[i].mod == 0 && i + 1 < n && tables::is_vowel_base(letters[i + 1].base)) {
    ++i;
  }
  // Trường hợp 'g' + 'i' + nguyên âm khác (vd: gia, giờ, giữa, giếng, giục)
  // Lưu ý: nếu 'i' là nguyên âm duy nhất (gì, gìn, gỉ) thì 'i' vẫn là nguyên âm chính!
  else if (i > 0 && letters[i - 1].base == 'g' && letters[i].base == 'i' && i == word_start(letters) + 1 &&
           i + 1 < n && tables::is_vowel_base(letters[i + 1].base)) {
    // Ngoại lệ: "giê" (giếng, giết) → 'i' vẫn thuộc phụ âm đầu "gi", nguyên âm là "ê"
    // "gia", "giơ", "giu", "gio" → 'i' thuộc phụ âm đầu "gi"
    ++i;
  }

  int v_start = i;
  while (i < n && tables::is_vowel_base(letters[i].base)) ++i;
  return {v_start, i};
}

// Chuyển chữ cái đầu tiên của chuỗi UTF-8 thành viết hoa (hỗ trợ cả tiếng Việt)
std::string capitalize_first_utf8(const std::string& s) {
  auto u32 = tables::utf8_to_u32(s);
  if (u32.empty()) return s;
  char32_t c = u32[0];
  if (c >= 'a' && c <= 'z') {
    u32[0] = c - 'a' + 'A';
  } else if (c == U'\u0111') {
    u32[0] = U'\u0110';
  } else {
    for (int g = 0; g < 12; ++g) {
      for (int t = 0; t < 6; ++t) {
        if (tables::VOWEL_LOWER[g][t] == c) {
          u32[0] = tables::VOWEL_UPPER[g][t];
          goto done;
        }
      }
    }
  }
done:
  std::string out;
  for (char32_t cp : u32) tables::append_utf8(out, cp);
  return out;
}

std::string upper_all_utf8(const std::string& s) {
  auto u32 = tables::utf8_to_u32(s);
  for (auto& c : u32) {
    if (c >= 'a' && c <= 'z') {
      c = c - 'a' + 'A';
    } else if (c == U'\u0111') {
      c = U'\u0110';
    } else {
      for (int g = 0; g < 12; ++g) {
        for (int t = 0; t < 6; ++t) {
          if (tables::VOWEL_LOWER[g][t] == c) {
            c = tables::VOWEL_UPPER[g][t];
            break;
          }
        }
      }
    }
  }
  std::string out;
  for (char32_t cp : u32) tables::append_utf8(out, cp);
  return out;
}

}  // namespace

Engine::Engine() = default;
Engine::Engine(const Config& cfg) : cfg_(cfg) {}

void Engine::set_config(const Config& cfg) {
  cfg_ = cfg;
  reset();
}

void Engine::set_enabled(bool on) {
  if (cfg_.enabled != on) {
    cfg_.enabled = on;
    reset();
  }
}

void Engine::toggle_enabled() {
  set_enabled(!cfg_.enabled);
}

void Engine::reset() {
  letters_.clear();
  raw_keys_.clear();
  modified_ = false;
  raw_locked_ = false;
  last_rendered_.clear();
  prev_delimiter_ = 0;
}

std::string Engine::render_unicode() const {
  std::string out;
  out.reserve(letters_.size() * 2);
  for (const auto& l : letters_) {
    tables::append_utf8(out, tables::compose_char(l.base, l.upper, l.mod, l.tone));
  }
  return out;
}

std::string Engine::render_encoded() const {
  std::string uni = render_unicode();
  if (cfg_.charset == Charset::Unicode) return uni;
  return convert_text(uni, Charset::Unicode, cfg_.charset);
}

std::string Engine::current_word() const { return render_encoded(); }
std::string Engine::current_unicode() const { return render_unicode(); }

KeyResult Engine::diff_update() {
  std::string next = render_encoded();
  // Compare UTF-8 directly. Accented letters may share initial bytes,
  // so back up to the start of the first changed code point.
  size_t common = 0;
  while (common < last_rendered_.size() && common < next.size() &&
         last_rendered_[common] == next[common]) ++common;
  while (common && common < next.size() &&
         (static_cast<unsigned char>(next[common]) & 0xc0) == 0x80) --common;

  KeyResult res;
  for (size_t i = common; i < last_rendered_.size(); ++i) {
    if ((static_cast<unsigned char>(last_rendered_[i]) & 0xc0) != 0x80) ++res.backspace_count;
  }
  res.text = next.substr(common);
  last_rendered_ = std::move(next);
  res.handled = true;
  return res;
}

bool Engine::is_onset_obviously_foreign() const {
  if (!cfg_.spell_check) return false;
  if (letters_.empty()) return false;
  int n = static_cast<int>(letters_.size());
  auto [vs, ve] = find_vowel_span(letters_);
  if (vs == 0) return false;

  std::string onset;
  for (int i = word_start(letters_); i < vs; ++i) {
    if (letters_[i].base == 'd' && letters_[i].mod == 4) onset += "dd";
    else onset.push_back(letters_[i].base);
  }
  const auto& valid = tables::valid_onsets();
  if (valid.count(onset)) return false;
  // Khi chưa có nguyên âm nào sau đó, cho phép đang gõ dở 'q' (trước khi gõ 'u')
  if (vs == n && onset == "q") return false;
  return true;
}

int Engine::pick_tone_index() const {
  auto [vs, ve] = find_vowel_span(letters_);
  int vlen = ve - vs;
  if (vlen <= 0) return -1;
  if (vlen == 1) return vs;

  int n = static_cast<int>(letters_.size());
  bool has_coda = (ve < n);

  // Ưu tiên nguyên âm có dấu phụ (â, ă, ê, ô, ơ, ư)
  int mod_idx = -1;
  int mod_count = 0;
  for (int i = vs; i < ve; ++i) {
    if (letters_[i].mod != 0) {
      mod_idx = i; // nếu có 2 dấu phụ như ươ → lấy cái thứ 2 (ơ)
      ++mod_count;
    }
  }
  if (mod_count >= 1) {
    // Ngoại lệ: "ưu" (chữ ư có móc + u không móc) → dấu đặt ở ư (đầu)
    if (vlen == 2 && letters_[vs].base == 'u' && letters_[vs].mod == 3 && letters_[vs + 1].base == 'u') {
      return vs;
    }
    return mod_idx;
  }

  if (vlen >= 3) {
    // Cụm 3 nguyên âm không dấu phụ (oai, oay, oeo, uya, uyu): đặt ở nguyên âm giữa
    return vs + 1;
  }

  // Cụm 2 nguyên âm không dấu phụ
  char v0 = letters_[vs].base;
  char v1 = letters_[vs + 1].base;
  if (has_coda) {
    // Có phụ âm cuối (toán, tuần, kiến, hoặc...) → luôn đặt ở nguyên âm thứ 2
    return vs + 1;
  }
  // Không có phụ âm cuối: oa, oe, uy tuân theo kiểu mới / kiểu cũ
  if ((v0 == 'o' && (v1 == 'a' || v1 == 'e')) || (v0 == 'u' && v1 == 'y')) {
    return cfg_.modern_tone ? (vs + 1) : vs;
  }
  // Còn lại (ai, ao, au, ay, eo, ia, iu, oi, ua, ui, uo): đặt ở nguyên âm đầu
  return vs;
}

void Engine::reposition_tone() {
  uint8_t existing = 0;
  for (auto& l : letters_) {
    if (l.tone != 0) {
      existing = l.tone;
      l.tone = 0;
    }
  }
  if (existing == 0) return;
  int idx = pick_tone_index();
  if (idx >= 0) letters_[idx].tone = existing;
}

bool Engine::apply_tone(uint8_t tone) {
  int idx = pick_tone_index();
  if (idx < 0) return false;

  // Nếu từ đã có phụ âm cuối nhưng tắt free_tone → không cho đặt dấu sau phụ âm cuối
  auto [vs, ve] = find_vowel_span(letters_);
  if (!cfg_.free_tone && ve < static_cast<int>(letters_.size())) return false;

  // Tìm xem hiện tại có dấu nào không
  uint8_t cur_tone = 0;
  for (const auto& l : letters_) {
    if (l.tone != 0) { cur_tone = l.tone; break; }
  }

  if (cur_tone == tone) {
    // Gõ lặp lại đúng phím dấu đang có → xóa dấu và hoàn tác (chèn ký tự gốc)
    for (auto& l : letters_) l.tone = 0;
    raw_locked_ = true;
    return false;
  }

  for (auto& l : letters_) l.tone = 0;
  letters_[idx].tone = tone;
  modified_ = true;
  return true;
}

bool Engine::remove_tone() {
  bool had = false;
  for (auto& l : letters_) {
    if (l.tone != 0) {
      l.tone = 0;
      had = true;
    }
  }
  if (had) modified_ = true;
  return had;
}

bool Engine::apply_circumflex(char target) {
  // Tìm chữ cái phù hợp (từ cuối về đầu; nếu tắt free_tone chỉ xét ký tự cuối cùng)
  int start = static_cast<int>(letters_.size()) - 1;
  int stop = cfg_.free_tone ? 0 : start;
  for (int i = start; i >= stop; --i) {
    if (letters_[i].base == target) {
      // Trường hợp gõ vần "oeo" (vd. ngoèo, khoèo): chữ 'o' thứ hai đứng sau 'oe' là nguyên âm cuối, không tạo 'ôe'
      if (target == 'o' && i + 1 <= start && letters_[i + 1].base == 'e' && letters_[i].mod == 0) {
        return false;
      }
      if (letters_[i].mod == 1) {
        // Gõ lặp aa+a / ee+e / oo+o → bỏ mũ và khóa để chèn ký tự gốc
        letters_[i].mod = 0;
        reposition_tone();
        raw_locked_ = true;
        return false;
      }
      letters_[i].mod = 1;
      reposition_tone();
      modified_ = true;
      return true;
    }
  }
  return false;
}

bool Engine::apply_breve() {
  int start = static_cast<int>(letters_.size()) - 1;
  int stop = cfg_.free_tone ? 0 : start;
  for (int i = start; i >= stop; --i) {
    if (letters_[i].base == 'a') {
      if (letters_[i].mod == 2) {
        letters_[i].mod = 0;
        reposition_tone();
        raw_locked_ = true;
        return false;
      }
      letters_[i].mod = 2;
      reposition_tone();
      modified_ = true;
      return true;
    }
  }
  return false;
}

bool Engine::apply_horn(char target_hint) {
  int n = static_cast<int>(letters_.size());
  // Ưu tiên cụm "uo" → "ươ" (trừ khi là "qu" + "o")
  for (int i = n - 2; i >= 0; --i) {
    if (letters_[i].base == 'u' && letters_[i + 1].base == 'o') {
      bool is_qu = (i > 0 && letters_[i - 1].base == 'q');
      if (is_qu) {
        // Chỉ biến 'o' → 'ơ' (quơ)
        if (letters_[i + 1].mod == 3) {
          letters_[i + 1].mod = 0;
          reposition_tone();
          raw_locked_ = true;
          return false;
        }
        letters_[i + 1].mod = 3;
        reposition_tone();
        modified_ = true;
        return true;
      }
      if (letters_[i].mod == 3 && letters_[i + 1].mod == 3) {
        // Hoàn tác cụm ươ → uo
        letters_[i].mod = 0;
        letters_[i + 1].mod = 0;
        reposition_tone();
        raw_locked_ = true;
        return false;
      }
      letters_[i].mod = 3;
      letters_[i + 1].mod = 3;
      reposition_tone();
      modified_ = true;
      return true;
    }
  }

  // Tìm đơn lẻ 'o' hoặc 'u' (tránh biến 'u' trong 'qu')
  int stop = cfg_.free_tone ? 0 : std::max(0, n - 1);
  for (int i = n - 1; i >= stop; --i) {
    char b = letters_[i].base;
    if (b != 'o' && b != 'u') continue;
    if (target_hint != 0 && b != target_hint) continue;
    if (b == 'u' && i > 0 && letters_[i - 1].base == 'q') continue;
    if (letters_[i].mod == 3) {
      if (letters_[i].from_w) {
        // 'ư' được sinh từ phím 'w' độc lập → xóa chữ 'ư' này để phím 'w' mới chèn thành đúng 'w'
        letters_.erase(letters_.begin() + i);
      } else {
        letters_[i].mod = 0;
      }
      reposition_tone();
      raw_locked_ = true;
      return false;
    }
    letters_[i].mod = 3;
    reposition_tone();
    modified_ = true;
    return true;
  }
  return false;
}

bool Engine::apply_stroke() {
  int n = static_cast<int>(letters_.size());
  int stop = cfg_.free_tone ? 0 : std::max(0, n - 1);
  for (int i = n - 1; i >= stop; --i) {
    if (letters_[i].base == 'd') {
      // Trong tiếng Việt, 'đ' chỉ xuất hiện ở đầu âm tiết (vị trí 0)
      if (i != 0) continue;
      if (letters_[i].mod == 4) {
        letters_[i].mod = 0;
        raw_locked_ = true;
        return false;
      }
      letters_[i].mod = 4;
      modified_ = true;
      return true;
    }
  }
  return false;
}

bool Engine::try_apply_telex(char ch) {
  char low = to_lower_ascii(ch);
  bool up = (ch >= 'A' && ch <= 'Z');

  // Kiểm tra nhanh nếu phụ âm đầu rõ ràng không phải tiếng Việt → không biến đổi
  if (is_onset_obviously_foreign()) return false;

  switch (low) {
    case 's': return apply_tone(1);
    case 'f': return apply_tone(2);
    case 'r': return apply_tone(3);
    case 'x': return apply_tone(4);
    case 'j': return apply_tone(5);
    case 'z': return remove_tone();
    case 'a': return apply_circumflex('a');
    case 'e': return apply_circumflex('e');
    case 'o': return apply_circumflex('o');
    case 'd': return apply_stroke();
    case 'w': {
      // Nếu cụm nguyên âm đang là "oa" (vd. ngoa, hoa, xoa...) → 'w' ưu tiên biến 'a' thành 'ă' (ngoă, hoă)
      int n = static_cast<int>(letters_.size());
      bool prefer_breve = false;
      for (int i = n - 1; i >= 1; --i) {
        if (letters_[i].base == 'a' && letters_[i - 1].base == 'o' && letters_[i - 1].mod == 0) {
          prefer_breve = true;
          break;
        }
      }
      if (prefer_breve) {
        if (apply_breve()) return true;
        if (raw_locked_) return false;
      }
      // Thử biến đổi móc (uo→ươ, o→ơ, u→ư) hoặc trăng (a→ă)
      if (apply_horn(0)) return true;
      if (raw_locked_) return false; // vừa hoàn tác ơ/ư
      if (!prefer_breve) {
        if (apply_breve()) return true;
        if (raw_locked_) return false; // vừa hoàn tác ă
      }
      // Gõ 'w' độc lập thành 'ư' (nếu bật và chưa có nguyên âm nào)
      if (cfg_.telex_w_as_u_horn) {
        auto [vs, ve] = find_vowel_span(letters_);
        if (vs == ve) {
          letters_.push_back(Letter{'u', up, 3, 0, true});
          modified_ = true;
          return true;
        }
      }
      return false;
    }
    default:
      return false;
  }
}

bool Engine::try_apply_vni(char ch) {
  if (is_onset_obviously_foreign()) return false;
  switch (ch) {
    case '1': return apply_tone(1);
    case '2': return apply_tone(2);
    case '3': return apply_tone(3);
    case '4': return apply_tone(4);
    case '5': return apply_tone(5);
    case '0': return remove_tone();
    case '6': {
      // Biến đổi nguyên âm gần nhất trong {a, e, o} thành mũ
      int n = static_cast<int>(letters_.size());
      for (int i = n - 1; i >= 0; --i) {
        char b = letters_[i].base;
        if (b == 'a' || b == 'e' || b == 'o') return apply_circumflex(b);
      }
      return false;
    }
    case '7': return apply_horn(0);
    case '8': return apply_breve();
    case '9': return apply_stroke();
    default:
      return false;
  }
}

bool Engine::check_current_spelling(bool final_check) const {
  if (letters_.empty()) return true;
  int n = static_cast<int>(letters_.size());

  // 1. Tách phụ âm đầu, cụm nguyên âm, phụ âm cuối
  auto [vs, ve] = find_vowel_span(letters_);
  if (vs == ve) {
    // Cho phép từ viết tắt tiếng Việt phổ biến dùng chữ 'đ' không có nguyên âm: đ, đc, đt, đk, đg, đh, đb, đn, đv, đs...
    // (đặc biệt trong VNI: người dùng chủ động gõ d9c -> đc, d9 -> đ, không được bung số 9 ra lại!)
    if (letters_[0].base == 'd' && letters_[0].mod == 4 && letters_.size() <= 3) {
      bool ok_abbr = true;
      for (size_t i = 1; i < letters_.size(); ++i) {
        if (letters_[i].mod != 0 || letters_[i].tone != 0) { ok_abbr = false; break; }
      }
      if (ok_abbr) return true;
    }
    for (const auto& l : letters_) {
      if (l.mod != 0 || l.tone != 0) return false;
    }
    return true;
  }

  std::string onset;
  for (int i = word_start(letters_); i < vs; ++i) {
    if (letters_[i].base == 'd' && letters_[i].mod == 4) onset += "dd";
    else onset.push_back(letters_[i].base);
  }
  if (!tables::valid_onsets().count(onset)) return false;

  std::string coda;
  for (int i = ve; i < n; ++i) {
    if (letters_[i].mod != 0 || letters_[i].tone != 0) return false;
    coda.push_back(letters_[i].base);
  }
  if (!tables::valid_codas().count(coda)) return false;

  // 2. Kiểm tra cụm nguyên âm
  std::string vcluster;
  uint8_t tone = 0;
  for (int i = vs; i < ve; ++i) {
    vcluster += vowel_token(letters_[i].base, letters_[i].mod);
    if (letters_[i].tone != 0) tone = letters_[i].tone;
  }
  if (!tables::valid_vowel_clusters().count(vcluster)) return false;

  // 3. Luật chính tả phụ âm đầu đi với nguyên âm đầu tiên
  char first_v = letters_[vs].base;
  if (onset == "c" && (first_v == 'i' || first_v == 'e' || first_v == 'y')) return false;
  if ((onset == "k" || onset == "gh" || onset == "ngh") &&
      first_v != 'i' && first_v != 'e' && first_v != 'y') return false;

  // 4. Luật phụ âm cuối với nguyên âm cụ thể
  if (final_check) {
    // Các vần khép bắt buộc có phụ âm cuối: ă (aw), â (aa) không đứng một mình (trừ gõ chữ cái đơn không dấu)
    if ((vcluster == "aw" || vcluster == "aa" || vcluster == "oaw" || vcluster == "uaa") && coda.empty()) {
      return false;
    }
    // Phụ âm cuối tắc (c, ch, p, t) chỉ đi với thanh Sắc (1) hoặc Nặng (5)
    if (coda == "c" || coda == "ch" || coda == "p" || coda == "t") {
      if (tone != 0 && tone != 1 && tone != 5) return false;
    }
    // Nguyên âm đôi kết thúc bằng bán âm (ai, ao, au, ay, eo, iu, oi, ui, ...) không thể có phụ âm cuối
    if (!coda.empty()) {
      if (vcluster == "ai" || vcluster == "ao" || vcluster == "au" || vcluster == "ay" ||
          vcluster == "aau" || vcluster == "aay" || vcluster == "eo" || vcluster == "eeu" ||
          vcluster == "ia" || vcluster == "iu" || vcluster == "oi" || vcluster == "ooi" ||
          vcluster == "owi" || vcluster == "ui" || vcluster == "uwi" || vcluster == "uwu" ||
          vcluster == "ieeu" || vcluster == "oai" || vcluster == "oay" || vcluster == "oeo" ||
          vcluster == "uaay" || vcluster == "uooi" || vcluster == "uowi" || vcluster == "uowu" ||
          vcluster == "uwowi" || vcluster == "uwowu" || vcluster == "uya" || vcluster == "uyu" ||
          vcluster == "yeeu") {
        return false;
      }
    }
    // "ch" / "nh" chỉ đi sau a, ê, i, y, oa, uy, uê (không đi sau o, u, ơ, ư, ô, â, ă)
    if (coda == "ch" || coda == "nh") {
      if (vcluster != "a" && vcluster != "ee" && vcluster != "i" && vcluster != "y" &&
          vcluster != "oa" && vcluster != "uy" && vcluster != "uee" && vcluster != "e") {
        return false;
      }
    }
  }
  return true;
}

KeyResult Engine::commit_and_reset(char delimiter) {
  KeyResult res;
  if (letters_.empty() && raw_keys_.empty()) {
    reset();
    prev_delimiter_ = delimiter;
    return res;
  }

  // 1. Kiểm tra bảng gõ tắt (macro) — không bung trong ngữ cảnh URL, tên miền, đường dẫn, email, định danh code
  bool blocked_macro_context =
      is_url_or_ident_prefix(prev_delimiter_) || is_url_or_ident_suffix(delimiter);
  if (cfg_.macro_enabled && !blocked_macro_context && !cfg_.macros.empty() && !raw_keys_.empty()) {
    std::string lower_raw;
    lower_raw.reserve(raw_keys_.size());
    bool all_upper = true;
    bool first_upper = (raw_keys_[0] >= 'A' && raw_keys_[0] <= 'Z');
    for (char c : raw_keys_) {
      lower_raw.push_back(to_lower_ascii(c));
      if (c >= 'a' && c <= 'z') all_upper = false;
    }
    auto it = cfg_.macros.find(raw_keys_);
    bool exact_case = (it != cfg_.macros.end());
    if (!exact_case) it = cfg_.macros.find(lower_raw);
    if (it != cfg_.macros.end()) {
      std::string expanded = it->second;
      if (!exact_case) {
        if (all_upper && raw_keys_.size() >= 2) expanded = upper_all_utf8(expanded);
        else if (first_upper) expanded = capitalize_first_utf8(expanded);
      }
      if (cfg_.charset != Charset::Unicode) {
        expanded = convert_text(expanded, Charset::Unicode, cfg_.charset);
      }
      res.handled = true;
      res.backspace_count = tables::utf8_codepoint_count(last_rendered_);
      res.text = expanded;
      if (delimiter != 0) res.text.push_back(delimiter);
      reset();
      prev_delimiter_ = delimiter;
      return res;
    }
  }

  // 2. Tự động khôi phục từ tiếng Anh nếu đã bị biến đổi mà sai chính tả tiếng Việt
  // (Nếu người dùng đã gõ lặp để hoàn tác sạch hết dấu Việt như aaa->aa, ass->as, ww->w thì giữ nguyên;
  // còn nếu vẫn sót dấu tiếng Việt như "sêvr" từ "server" thì khôi phục về nguyên bản!)
  bool still_has_mark = false;
  for (const auto& l : letters_) {
    if (l.mod != 0 || l.tone != 0) { still_has_mark = true; break; }
  }
  if (modified_ && (!raw_locked_ || still_has_mark) && cfg_.spell_check && cfg_.auto_restore_english && !check_current_spelling(true)) {
    std::string restored = raw_keys_;
    if (restored != last_rendered_) {
      auto prev_u32 = tables::utf8_to_u32(last_rendered_);
      auto next_u32 = tables::utf8_to_u32(restored);
      size_t common = 0;
      while (common < prev_u32.size() && common < next_u32.size() && prev_u32[common] == next_u32[common]) ++common;
      res.handled = true;
      res.backspace_count = static_cast<int>(prev_u32.size() - common);
      for (size_t i = common; i < next_u32.size(); ++i) tables::append_utf8(res.text, next_u32[i]);
      if (delimiter != 0) res.text.push_back(delimiter);
      reset();
      prev_delimiter_ = delimiter;
      return res;
    }
  }

  reset();
  prev_delimiter_ = delimiter;
  return res;
}

KeyResult Engine::process_char(char ch) {
  if (!cfg_.enabled) return KeyResult{};

  // Phím kết thúc từ
  if (is_word_break_char(ch)) {
    return commit_and_reset(ch);
  }

  // Chỉ xử lý chữ cái (và số 0-9 khi dùng VNI)
  bool is_alpha = is_alpha_ascii(ch);
  bool is_vni_key = (cfg_.method == InputMethod::VNI && is_digit_ascii(ch));
  if (!is_alpha && !is_vni_key) {
    return commit_and_reset(ch);
  }

  // Từ quá dài (không phải âm tiết tiếng Việt, vd. URL/biến code) → thôi không biến đổi
  if (raw_keys_.size() >= 16) {
    raw_keys_.push_back(ch);
    letters_.push_back(Letter{to_lower_ascii(ch), ch >= 'A' && ch <= 'Z', 0, 0});
    last_rendered_.push_back(ch);
    return KeyResult{};
  }

  raw_keys_.push_back(ch);

  bool transformed = false;
  if (!raw_locked_) {
    if (cfg_.method == InputMethod::Telex && is_alpha) {
      transformed = try_apply_telex(ch);
    } else if (cfg_.method == InputMethod::VNI && is_vni_key) {
      transformed = try_apply_vni(ch);
    }
  }

  if (!transformed) {
    // Chèn ký tự mới vào cuối từ
    Letter l;
    l.base = to_lower_ascii(ch);
    l.upper = (ch >= 'A' && ch <= 'Z');
    letters_.push_back(l);

    // Until a transformation occurs, the application already has the
    // exact ASCII prefix. Keep it for the next tone or macro expansion.
    if (!modified_ && cfg_.charset == Charset::Unicode) {
      last_rendered_.push_back(ch);
      return KeyResult{};
    }

    // Hoàn thiện ưo thành ươ khi có phụ âm cuối hoặc vần ươi, ươu.
    // Chờ ký tự tiếp theo để vẫn cho phép gõ móc riêng cho o (ngu7o7i2).
    if (!raw_locked_ && !is_onset_obviously_foreign() && letters_.size() >= 3) {
      auto [vs, ve] = find_vowel_span(letters_);
      const bool has_coda = ve - vs == 2 && ve < static_cast<int>(letters_.size());
      const bool glide = ve - vs == 3 && (letters_[vs + 2].base == 'i' || letters_[vs + 2].base == 'u');
      if ((has_coda || glide) &&
          letters_[vs].base == 'u' && letters_[vs].mod == 3 &&
          letters_[vs + 1].base == 'o' && letters_[vs + 1].mod == 0) {
        letters_[vs + 1].mod = 3;
        modified_ = true;
      }
    }

    // Đặt lại vị trí dấu thanh nếu thêm nguyên âm hoặc phụ âm cuối (vd: hoà + n → hoàn, tié + n → tiến)
    if (!raw_locked_ && modified_) {
      reposition_tone();
    }
  }

  KeyResult diff = diff_update();
  // Nếu thực chất chỉ là chèn đúng 1 ký tự gốc vừa bấm (không xóa gì, không biến đổi gì)
  // thì trả handled=false để OS tự gõ phím đó (tốc độ tức thì, 0 nhấp nháy)!
  if (diff.backspace_count == 0 && diff.text.size() == 1 && diff.text[0] == ch) {
    diff.handled = false;
    diff.text.clear();
  }
  return diff;
}

KeyResult Engine::process_backspace() {
  if (!cfg_.enabled || letters_.empty()) {
    reset();
    return KeyResult{};
  }
  letters_.pop_back();
  if (!raw_keys_.empty()) raw_keys_.pop_back();

  if (letters_.empty()) {
    reset();
    return KeyResult{};
  }

  // Nếu từ vẫn còn dấu ở vị trí sai sau khi xóa phụ âm cuối (vd. "hoàn" xóa "n" → "hoà" / "hòa")
  // ta cập nhật lại vị trí dấu và đồng bộ last_rendered_!
  std::string before_bs = last_rendered_;
  auto prev_u32 = tables::utf8_to_u32(before_bs);
  if (prev_u32.size() > 0) prev_u32.pop_back();
  std::string after_os_bs;
  for (char32_t cp : prev_u32) tables::append_utf8(after_os_bs, cp);

  if (modified_ && !raw_locked_) {
    reposition_tone();
  }
  std::string desired = render_encoded();
  last_rendered_ = desired;

  if (desired == after_os_bs) {
    // OS tự xóa 1 ký tự là đã khớp hoàn toàn!
    return KeyResult{};
  }

  // Cần cập nhật lại phần lệch (ví dụ xóa 'n' trong "hoàn" với dấu kiểu cũ → "hòa")
  auto os_u32 = tables::utf8_to_u32(after_os_bs);
  auto des_u32 = tables::utf8_to_u32(desired);
  size_t common = 0;
  while (common < os_u32.size() && common < des_u32.size() && os_u32[common] == des_u32[common]) ++common;
  KeyResult res;
  res.handled = true;
  // +1 vì OS chưa xóa phím Backspace khi handled=true
  res.backspace_count = static_cast<int>(os_u32.size() - common) + 1;
  for (size_t i = common; i < des_u32.size(); ++i) tables::append_utf8(res.text, des_u32[i]);
  return res;
}

KeyResult Engine::process_word_break(char delimiter) {
  if (!cfg_.enabled) {
    reset();
    return KeyResult{};
  }
  return commit_and_reset(delimiter);
}

KeyResult Engine::restore_raw() {
  if (!cfg_.enabled || !modified_ || raw_keys_.empty() || raw_keys_ == last_rendered_) {
    return KeyResult{};
  }
  KeyResult res;
  res.handled = true;
  res.backspace_count = tables::utf8_codepoint_count(last_rendered_);
  res.text = raw_keys_;
  letters_.clear();
  for (char c : raw_keys_) {
    letters_.push_back(Letter{to_lower_ascii(c), c >= 'A' && c <= 'Z', 0, 0});
  }
  modified_ = false;
  raw_locked_ = true;
  last_rendered_ = raw_keys_;
  return res;
}

bool Engine::is_valid_vietnamese_word(const std::string& utf8_word) {
  auto u32 = tables::utf8_to_u32(utf8_word);
  if (u32.empty()) return false;
  Engine tmp;
  for (char32_t cp : u32) {
    Letter l;
    bool matched = false;
    if (cp == U'\u0111' || cp == U'\u0110') {
      l = Letter{'d', cp == U'\u0110', 4, 0};
      matched = true;
    } else if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) {
      l = Letter{to_lower_ascii(static_cast<char>(cp)), cp >= 'A' && cp <= 'Z', 0, 0};
      matched = true;
    } else {
      static constexpr char bases[12] = {'a', 'a', 'a', 'e', 'e', 'i', 'o', 'o', 'o', 'u', 'u', 'y'};
      static constexpr uint8_t mods[12] = {0, 2, 1, 0, 1, 0, 0, 1, 3, 0, 3, 0};
      for (int g = 0; g < 12 && !matched; ++g) {
        for (int t = 0; t < 6; ++t) {
          if (tables::VOWEL_LOWER[g][t] == cp) {
            l = Letter{bases[g], false, mods[g], static_cast<uint8_t>(t)};
            matched = true;
            break;
          }
          if (tables::VOWEL_UPPER[g][t] == cp) {
            l = Letter{bases[g], true, mods[g], static_cast<uint8_t>(t)};
            matched = true;
            break;
          }
        }
      }
    }
    if (!matched) return false;
    tmp.letters_.push_back(l);
  }
  return tmp.check_current_spelling(true);
}

std::string Engine::convert_text(const std::string& input, Charset from, Charset to) {
  if (from == to || input.empty()) return input;

  // Bước 1: Đưa về Unicode (u32)
  std::vector<char32_t> uni;
  if (from == Charset::Unicode) {
    uni = tables::utf8_to_u32(input);
  } else if (from == Charset::TCVN3) {
    static const std::unordered_map<char32_t, char32_t> rev_tcvn = [] {
      std::unordered_map<char32_t, char32_t> r;
      auto is_lower_viet = [](char32_t cp) {
        if (cp == U'\u0111') return true;
        for (int g = 0; g < 12; ++g)
          for (int t = 0; t < 6; ++t)
            if (tables::VOWEL_LOWER[g][t] == cp) return true;
        return false;
      };
      for (const auto& kv : tables::unicode_to_tcvn3_map()) {
        // Ưu tiên chữ thường cho các mã dùng chung hoa/thường của TCVN3
        if (!r.count(kv.second) || is_lower_viet(kv.first)) r[kv.second] = kv.first;
      }
      // Giữ nguyên các chữ hoa riêng của TCVN3 (0xA1..0xA7)
      r[0xA1] = U'\u0102'; r[0xA2] = U'\u00C2'; r[0xA3] = U'\u00CA';
      r[0xA4] = U'\u00D4'; r[0xA5] = U'\u01A0'; r[0xA6] = U'\u01AF'; r[0xA7] = U'\u0110';
      return r;
    }();
    for (char32_t cp : tables::utf8_to_u32(input)) {
      auto it = rev_tcvn.find(cp);
      uni.push_back(it != rev_tcvn.end() ? it->second : cp);
    }
  } else {
    // VNI-Windows → Unicode
    static const std::unordered_map<uint64_t, char32_t> rev_vni2 = [] {
      std::unordered_map<uint64_t, char32_t> r;
      for (const auto& kv : tables::unicode_to_vni_map()) {
        if (kv.second.size() == 2) {
          uint64_t k = (static_cast<uint64_t>(kv.second[0]) << 32) | kv.second[1];
          r[k] = kv.first;
        }
      }
      return r;
    }();
    static const std::unordered_map<char32_t, char32_t> rev_vni1 = [] {
      std::unordered_map<char32_t, char32_t> r;
      for (const auto& kv : tables::unicode_to_vni_map()) {
        if (kv.second.size() == 1) r[kv.second[0]] = kv.first;
      }
      return r;
    }();
    auto src = tables::utf8_to_u32(input);
    for (size_t i = 0; i < src.size(); ++i) {
      if (i + 1 < src.size()) {
        uint64_t k = (static_cast<uint64_t>(src[i]) << 32) | src[i + 1];
        auto it2 = rev_vni2.find(k);
        if (it2 != rev_vni2.end()) {
          uni.push_back(it2->second);
          ++i;
          continue;
        }
      }
      auto it1 = rev_vni1.find(src[i]);
      uni.push_back(it1 != rev_vni1.end() ? it1->second : src[i]);
    }
  }

  // Bước 2: Xuất từ Unicode sang bảng mã đích
  std::string out;
  if (to == Charset::Unicode) {
    for (char32_t cp : uni) tables::append_utf8(out, cp);
  } else if (to == Charset::TCVN3) {
    const auto& m = tables::unicode_to_tcvn3_map();
    for (char32_t cp : uni) {
      auto it = m.find(cp);
      tables::append_utf8(out, it != m.end() ? it->second : cp);
    }
  } else {
    const auto& m = tables::unicode_to_vni_map();
    for (char32_t cp : uni) {
      auto it = m.find(cp);
      if (it != m.end()) {
        for (char32_t vcp : it->second) tables::append_utf8(out, vcp);
      } else {
        tables::append_utf8(out, cp);
      }
    }
  }
  return out;
}

}  // namespace keypod
