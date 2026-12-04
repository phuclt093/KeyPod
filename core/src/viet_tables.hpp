#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace keypod::tables {

// Mã nhóm nguyên âm (12 dạng):
// 0:a, 1:ă, 2:â, 3:e, 4:ê, 5:i, 6:o, 7:ô, 8:ơ, 9:u, 10:ư, 11:y
// Thanh điệu: 0:ngang, 1:sắc, 2:huyền, 3:hỏi, 4:ngã, 5:nặng
inline constexpr char32_t VOWEL_LOWER[12][6] = {
    {U'a', U'\u00E1', U'\u00E0', U'\u1EA3', U'\u00E3', U'\u1EA1'}, // a á à ả ã ạ
    {U'\u0103', U'\u1EAF', U'\u1EB1', U'\u1EB3', U'\u1EB5', U'\u1EB7'}, // ă ắ ằ ẳ ẵ ặ
    {U'\u00E2', U'\u1EA5', U'\u1EA7', U'\u1EA9', U'\u1EAB', U'\u1EAD'}, // â ấ ầ ẩ ẫ ậ
    {U'e', U'\u00E9', U'\u00E8', U'\u1EBB', U'\u1EBD', U'\u1EB9'}, // e é è ẻ ẽ ẹ
    {U'\u00EA', U'\u1EBF', U'\u1EC1', U'\u1EC3', U'\u1EC5', U'\u1EC7'}, // ê ế ề ể ễ ệ
    {U'i', U'\u00ED', U'\u00EC', U'\u1EC9', U'\u0129', U'\u1ECB'}, // i í ì ỉ ĩ ị
    {U'o', U'\u00F3', U'\u00F2', U'\u1ECF', U'\u00F5', U'\u1ECD'}, // o ó ò ỏ õ ọ
    {U'\u00F4', U'\u1ED1', U'\u1ED3', U'\u1ED5', U'\u1ED7', U'\u1ED9'}, // ô ố ồ ổ ỗ ộ
    {U'\u01A1', U'\u1EDB', U'\u1EDD', U'\u1EDF', U'\u1EE1', U'\u1EE3'}, // ơ ớ ờ ở ỡ ợ
    {U'u', U'\u00FA', U'\u00F9', U'\u1EE7', U'\u0169', U'\u1EE5'}, // u ú ù ủ ũ ụ
    {U'\u01B0', U'\u1EE9', U'\u1EEB', U'\u1EED', U'\u1EEF', U'\u1EF1'}, // ư ứ ừ ử ữ ự
    {U'y', U'\u00FD', U'\u1EF3', U'\u1EF7', U'\u1EF9', U'\u1EF5'}, // y ý ỳ ỷ ỹ ỵ
};

inline constexpr char32_t VOWEL_UPPER[12][6] = {
    {U'A', U'\u00C1', U'\u00C0', U'\u1EA2', U'\u00C3', U'\u1EA0'}, // A Á À Ả Ã Ạ
    {U'\u0102', U'\u1EAE', U'\u1EB0', U'\u1EB2', U'\u1EB4', U'\u1EB6'}, // Ă Ắ Ằ Ẳ Ẵ Ặ
    {U'\u00C2', U'\u1EA4', U'\u1EA6', U'\u1EA8', U'\u1EAA', U'\u1EAC'}, // Â Ấ Ầ Ẩ Ẫ Ậ
    {U'E', U'\u00C9', U'\u00C8', U'\u1EBA', U'\u1EBC', U'\u1EB8'}, // E É È Ẻ Ẽ Ẹ
    {U'\u00CA', U'\u1EBE', U'\u1EC0', U'\u1EC2', U'\u1EC4', U'\u1EC6'}, // Ê Ế Ề Ể Ễ Ệ
    {U'I', U'\u00CD', U'\u00CC', U'\u1EC8', U'\u0128', U'\u1ECA'}, // I Í Ì Ỉ Ĩ Ị
    {U'O', U'\u00D3', U'\u00D2', U'\u1ECE', U'\u00D5', U'\u1ECC'}, // O Ó Ò Ỏ Õ Ọ
    {U'\u00D4', U'\u1ED0', U'\u1ED2', U'\u1ED4', U'\u1ED6', U'\u1ED8'}, // Ô Ố Ồ Ổ Ỗ Ộ
    {U'\u01A0', U'\u1EDA', U'\u1EDC', U'\u1EDE', U'\u1EE0', U'\u1EE2'}, // Ơ Ớ Ờ Ở Ỡ Ợ
    {U'U', U'\u00DA', U'\u00D9', U'\u1EE6', U'\u0168', U'\u1EE4'}, // U Ú Ù Ủ Ũ Ụ
    {U'\u01AF', U'\u1EE8', U'\u1EEA', U'\u1EEC', U'\u1EEE', U'\u1EF0'}, // Ư Ứ Ừ Ử Ữ Ự
    {U'Y', U'\u00DD', U'\u1EF2', U'\u1EF6', U'\u1EF8', U'\u1EF4'}, // Y Ý Ỳ Ỷ Ỹ Ỵ
};

inline bool is_vowel_base(char c) {
  return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
}

inline int vowel_group(char base, uint8_t mod) {
  switch (base) {
    case 'a': return mod == 2 ? 1 : (mod == 1 ? 2 : 0);
    case 'e': return mod == 1 ? 4 : 3;
    case 'i': return 5;
    case 'o': return mod == 1 ? 7 : (mod == 3 ? 8 : 6);
    case 'u': return mod == 3 ? 10 : 9;
    case 'y': return 11;
    default: return -1;
  }
}

inline char32_t compose_char(char base, bool upper, uint8_t mod, uint8_t tone) {
  if (base == 'd' && mod == 4) return upper ? U'\u0110' : U'\u0111'; // Đ / đ
  int g = vowel_group(base, mod);
  if (g >= 0 && tone < 6) {
    return upper ? VOWEL_UPPER[g][tone] : VOWEL_LOWER[g][tone];
  }
  char c = base;
  if (upper && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return static_cast<char32_t>(static_cast<unsigned char>(c));
}

inline void append_utf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

inline std::vector<char32_t> utf8_to_u32(const std::string& s) {
  std::vector<char32_t> out;
  size_t i = 0;
  while (i < s.size()) {
    unsigned char b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) {
      out.push_back(b);
      i += 1;
    } else if ((b & 0xE0) == 0xC0 && i + 1 < s.size()) {
      char32_t cp = ((b & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
      out.push_back(cp);
      i += 2;
    } else if ((b & 0xF0) == 0xE0 && i + 2 < s.size()) {
      char32_t cp = ((b & 0x0F) << 12)
                  | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6)
                  | (static_cast<unsigned char>(s[i + 2]) & 0x3F);
      out.push_back(cp);
      i += 3;
    } else if ((b & 0xF8) == 0xF0 && i + 3 < s.size()) {
      char32_t cp = ((b & 0x07) << 18)
                  | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12)
                  | ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6)
                  | (static_cast<unsigned char>(s[i + 3]) & 0x3F);
      out.push_back(cp);
      i += 4;
    } else {
      out.push_back(b);
      i += 1;
    }
  }
  return out;
}

inline int utf8_codepoint_count(const std::string& s) {
  int n = 0;
  for (unsigned char b : s) {
    if ((b & 0xC0) != 0x80) ++n;
  }
  return n;
}

// Tập phụ âm đầu hợp lệ tiếng Việt (đã chuẩn hóa lowercase; 'đ' đại diện bởi "dd")
inline const std::unordered_set<std::string>& valid_onsets() {
  static const std::unordered_set<std::string> s = {
      "", "b", "c", "ch", "d", "dd", "g", "gh", "gi", "h", "k", "kh",
      "l", "m", "n", "ng", "ngh", "nh", "p", "ph", "qu", "r", "s",
      "t", "th", "tr", "v", "x"
  };
  return s;
}

// Tập phụ âm cuối hợp lệ tiếng Việt
inline const std::unordered_set<std::string>& valid_codas() {
  static const std::unordered_set<std::string> s = {
      "", "c", "ch", "m", "n", "ng", "nh", "p", "t"
  };
  return s;
}

// Cụm nguyên âm hợp lệ trong tiếng Việt (mã hóa bằng ký hiệu ASCII chuẩn:
// a, aw=ă, aa=â, e, ee=ê, i, o, oo=ô, ow=ơ, u, uw=ư, y)
inline const std::unordered_set<std::string>& valid_vowel_clusters() {
  static const std::unordered_set<std::string> s = {
      // Nguyên âm đơn
      "a", "aw", "aa", "e", "ee", "i", "o", "oo", "ow", "u", "uw", "y",
      // Nguyên âm đôi
      "ai", "ao", "au", "ay",
      "aau", "aay",
      "eo", "eeu",
      "ia", "iee", "iu",
      "oa", "oaw", "oe", "oi",
      "ooi", "owi",
      "ua", "uaa", "uee", "ui", "uo", "uoo", "uow", "uy",
      "uwa", "uwi", "uwo", "uwow", "uwu",
      "yee",
      // Nguyên âm ba
      "ieeu", "oai", "oay", "oeo", "uaay", "uooi", "uowi", "uowu",
      "uwowi", "uwowu", "uya", "uyee", "uyu", "yeeu"
  };
  return s;
}

// Bảng mã TCVN3 (ABC - mã codepoint 8-bit tương ứng với font .VnTime)
inline const std::unordered_map<char32_t, char32_t>& unicode_to_tcvn3_map() {
  static const std::unordered_map<char32_t, char32_t> m = {
      {U'\u0102', 0xA1}, {U'\u00C2', 0xA2}, {U'\u00CA', 0xA3}, {U'\u00D4', 0xA4},
      {U'\u01A0', 0xA5}, {U'\u01AF', 0xA6}, {U'\u0110', 0xA7},
      {U'\u0103', 0xA8}, {U'\u00E2', 0xA9}, {U'\u00EA', 0xAA}, {U'\u00F4', 0xAB},
      {U'\u01A1', 0xAC}, {U'\u01B0', 0xAD}, {U'\u0111', 0xAE},
      // a
      {U'\u00E0', 0xB5}, {U'\u1EA3', 0xB6}, {U'\u00E3', 0xB7}, {U'\u00E1', 0xB8}, {U'\u1EA1', 0xB9},
      {U'\u00C0', 0xB5}, {U'\u1EA2', 0xB6}, {U'\u00C3', 0xB7}, {U'\u00C1', 0xB8}, {U'\u1EA0', 0xB9},
      // ă
      {U'\u1EB1', 0xBB}, {U'\u1EB3', 0xBC}, {U'\u1EB5', 0xBD}, {U'\u1EAF', 0xBE}, {U'\u1EB7', 0xC6},
      {U'\u1EB0', 0xBB}, {U'\u1EB2', 0xBC}, {U'\u1EB4', 0xBD}, {U'\u1EAE', 0xBE}, {U'\u1EB6', 0xC6},
      // â
      {U'\u1EA7', 0xC7}, {U'\u1EA9', 0xC8}, {U'\u1EAB', 0xC9}, {U'\u1EA5', 0xCA}, {U'\u1EAD', 0xCB},
      {U'\u1EA6', 0xC7}, {U'\u1EA8', 0xC8}, {U'\u1EAA', 0xC9}, {U'\u1EA4', 0xCA}, {U'\u1EAC', 0xCB},
      // e
      {U'\u00E8', 0xCC}, {U'\u1EBB', 0xCE}, {U'\u1EBD', 0xCF}, {U'\u00E9', 0xD0}, {U'\u1EB9', 0xD1},
      {U'\u00C8', 0xCC}, {U'\u1EBA', 0xCE}, {U'\u1EBC', 0xCF}, {U'\u00C9', 0xD0}, {U'\u1EB8', 0xD1},
      // ê
      {U'\u1EC1', 0xD2}, {U'\u1EC3', 0xD3}, {U'\u1EC5', 0xD4}, {U'\u1EBF', 0xD5}, {U'\u1EC7', 0xD6},
      {U'\u1EC0', 0xD2}, {U'\u1EC2', 0xD3}, {U'\u1EC4', 0xD4}, {U'\u1EBE', 0xD5}, {U'\u1EC6', 0xD6},
      // i
      {U'\u00EC', 0xD7}, {U'\u1EC9', 0xD8}, {U'\u0129', 0xDC}, {U'\u00ED', 0xDD}, {U'\u1ECB', 0xDE},
      {U'\u00CC', 0xD7}, {U'\u1EC8', 0xD8}, {U'\u0128', 0xDC}, {U'\u00CD', 0xDD}, {U'\u1ECA', 0xDE},
      // o
      {U'\u00F2', 0xDF}, {U'\u1ECF', 0xE1}, {U'\u00F5', 0xE2}, {U'\u00F3', 0xE3}, {U'\u1ECD', 0xE4},
      {U'\u00D2', 0xDF}, {U'\u1ECE', 0xE1}, {U'\u00D5', 0xE2}, {U'\u00D3', 0xE3}, {U'\u1ECC', 0xE4},
      // ô
      {U'\u1ED3', 0xE5}, {U'\u1ED5', 0xE6}, {U'\u1ED7', 0xE7}, {U'\u1ED1', 0xE8}, {U'\u1ED9', 0xE9},
      {U'\u1ED2', 0xE5}, {U'\u1ED4', 0xE6}, {U'\u1ED6', 0xE7}, {U'\u1ED0', 0xE8}, {U'\u1ED8', 0xE9},
      // ơ
      {U'\u1EDD', 0xEA}, {U'\u1EDF', 0xEB}, {U'\u1EE1', 0xEC}, {U'\u1EDB', 0xED}, {U'\u1EE3', 0xEE},
      {U'\u1EDC', 0xEA}, {U'\u1EDE', 0xEB}, {U'\u1EE0', 0xEC}, {U'\u1EDA', 0xED}, {U'\u1EE2', 0xEE},
      // u
      {U'\u00F9', 0xEF}, {U'\u1EE7', 0xF1}, {U'\u0169', 0xF2}, {U'\u00FA', 0xF3}, {U'\u1EE5', 0xF4},
      {U'\u00D9', 0xEF}, {U'\u1EE6', 0xF1}, {U'\u0168', 0xF2}, {U'\u00DA', 0xF3}, {U'\u1EE4', 0xF4},
      // ư
      {U'\u1EEB', 0xF5}, {U'\u1EED', 0xF6}, {U'\u1EEF', 0xF7}, {U'\u1EE9', 0xF8}, {U'\u1EF1', 0xF9},
      {U'\u1EEA', 0xF5}, {U'\u1EEC', 0xF6}, {U'\u1EEE', 0xF7}, {U'\u1EE8', 0xF8}, {U'\u1EF0', 0xF9},
      // y
      {U'\u1EF3', 0xFA}, {U'\u1EF7', 0xFB}, {U'\u1EF9', 0xFC}, {U'\u00FD', 0xFD}, {U'\u1EF5', 0xFE},
      {U'\u1EF2', 0xFA}, {U'\u1EF6', 0xFB}, {U'\u1EF8', 0xFC}, {U'\u00DD', 0xFD}, {U'\u1EF4', 0xFE},
  };
  return m;
}

// Bảng mã VNI-Windows (chuỗi codepoint Latin-1 cho font VNI-Times)
inline const std::unordered_map<char32_t, std::u32string>& unicode_to_vni_map() {
  static const std::unordered_map<char32_t, std::u32string> m = {
      {U'\u0111', {0xF1}}, {U'\u0110', {0xD1}},
      // a
      {U'\u00E1', {U'a', 0xF9}}, {U'\u00E0', {U'a', 0xF8}}, {U'\u1EA3', {U'a', 0xFB}}, {U'\u00E3', {U'a', 0xF5}}, {U'\u1EA1', {U'a', 0xEF}},
      {U'\u00C1', {U'A', 0xD9}}, {U'\u00C0', {U'A', 0xD8}}, {U'\u1EA2', {U'A', 0xDB}}, {U'\u00C3', {U'A', 0xD5}}, {U'\u1EA0', {U'A', 0xCF}},
      // ă
      {U'\u0103', {U'a', 0xEA}}, {U'\u1EAF', {U'a', 0xE9}}, {U'\u1EB1', {U'a', 0xE8}}, {U'\u1EB3', {U'a', 0xFA}}, {U'\u1EB5', {U'a', 0xFC}}, {U'\u1EB7', {U'a', 0xEB}},
      {U'\u0102', {U'A', 0xCA}}, {U'\u1EAE', {U'A', 0xC9}}, {U'\u1EB0', {U'A', 0xC8}}, {U'\u1EB2', {U'A', 0xDA}}, {U'\u1EB4', {U'A', 0xDC}}, {U'\u1EB6', {U'A', 0xCB}},
      // â
      {U'\u00E2', {U'a', 0xE2}}, {U'\u1EA5', {U'a', 0xE1}}, {U'\u1EA7', {U'a', 0xE0}}, {U'\u1EA9', {U'a', 0xE5}}, {U'\u1EAB', {U'a', 0xE3}}, {U'\u1EAD', {U'a', 0xE4}},
      {U'\u00C2', {U'A', 0xC2}}, {U'\u1EA4', {U'A', 0xC1}}, {U'\u1EA6', {U'A', 0xC0}}, {U'\u1EA8', {U'A', 0xC5}}, {U'\u1EAA', {U'A', 0xC3}}, {U'\u1EAC', {U'A', 0xC4}},
      // e
      {U'\u00E9', {U'e', 0xF9}}, {U'\u00E8', {U'e', 0xF8}}, {U'\u1EBB', {U'e', 0xFB}}, {U'\u1EBD', {U'e', 0xF5}}, {U'\u1EB9', {U'e', 0xEF}},
      {U'\u00C9', {U'E', 0xD9}}, {U'\u00C8', {U'E', 0xD8}}, {U'\u1EBA', {U'E', 0xDB}}, {U'\u1EBC', {U'E', 0xD5}}, {U'\u1EB8', {U'E', 0xCF}},
      // ê
      {U'\u00EA', {U'e', 0xE2}}, {U'\u1EBF', {U'e', 0xE1}}, {U'\u1EC1', {U'e', 0xE0}}, {U'\u1EC3', {U'e', 0xE5}}, {U'\u1EC5', {U'e', 0xE3}}, {U'\u1EC7', {U'e', 0xE4}},
      {U'\u00CA', {U'E', 0xC2}}, {U'\u1EBE', {U'E', 0xC1}}, {U'\u1EC0', {U'E', 0xC0}}, {U'\u1EC2', {U'E', 0xC5}}, {U'\u1EC4', {U'E', 0xC3}}, {U'\u1EC6', {U'E', 0xC4}},
      // i
      {U'\u00ED', {0xED}}, {U'\u00EC', {0xEC}}, {U'\u1EC9', {0xE6}}, {U'\u0129', {0xF3}}, {U'\u1ECB', {0xF2}},
      {U'\u00CD', {0xCD}}, {U'\u00CC', {0xCC}}, {U'\u1EC8', {0xC6}}, {U'\u0128', {0xD3}}, {U'\u1ECA', {0xD2}},
      // o
      {U'\u00F3', {U'o', 0xF9}}, {U'\u00F2', {U'o', 0xF8}}, {U'\u1ECF', {U'o', 0xFB}}, {U'\u00F5', {U'o', 0xF5}}, {U'\u1ECD', {U'o', 0xEF}},
      {U'\u00D3', {U'O', 0xD9}}, {U'\u00D2', {U'O', 0xD8}}, {U'\u1ECE', {U'O', 0xDB}}, {U'\u00D5', {U'O', 0xD5}}, {U'\u1ECC', {U'O', 0xCF}},
      // ô
      {U'\u00F4', {U'o', 0xE2}}, {U'\u1ED1', {U'o', 0xE1}}, {U'\u1ED3', {U'o', 0xE0}}, {U'\u1ED5', {U'o', 0xE5}}, {U'\u1ED7', {U'o', 0xE3}}, {U'\u1ED9', {U'o', 0xE4}},
      {U'\u00D4', {U'O', 0xC2}}, {U'\u1ED0', {U'O', 0xC1}}, {U'\u1ED2', {U'O', 0xC0}}, {U'\u1ED4', {U'O', 0xC5}}, {U'\u1ED6', {U'O', 0xC3}}, {U'\u1ED8', {U'O', 0xC4}},
      // ơ
      {U'\u01A1', {0xF4}}, {U'\u1EDB', {0xF4, 0xF9}}, {U'\u1EDD', {0xF4, 0xF8}}, {U'\u1EDF', {0xF4, 0xFB}}, {U'\u1EE1', {0xF4, 0xF5}}, {U'\u1EE3', {0xF4, 0xEF}},
      {U'\u01A0', {0xD4}}, {U'\u1EDA', {0xD4, 0xD9}}, {U'\u1EDC', {0xD4, 0xD8}}, {U'\u1EDE', {0xD4, 0xDB}}, {U'\u1EE0', {0xD4, 0xD5}}, {U'\u1EE2', {0xD4, 0xCF}},
      // u
      {U'\u00FA', {U'u', 0xF9}}, {U'\u00F9', {U'u', 0xF8}}, {U'\u1EE7', {U'u', 0xFB}}, {U'\u0169', {U'u', 0xF5}}, {U'\u1EE5', {U'u', 0xEF}},
      {U'\u00DA', {U'U', 0xD9}}, {U'\u00D9', {U'U', 0xD8}}, {U'\u1EE6', {U'U', 0xDB}}, {U'\u0168', {U'U', 0xD5}}, {U'\u1EE4', {U'U', 0xCF}},
      // ư
      {U'\u01B0', {0xF6}}, {U'\u1EE9', {0xF6, 0xF9}}, {U'\u1EEB', {0xF6, 0xF8}}, {U'\u1EED', {0xF6, 0xFB}}, {U'\u1EEF', {0xF6, 0xF5}}, {U'\u1EF1', {0xF6, 0xEF}},
      {U'\u01AF', {0xD6}}, {U'\u1EE8', {0xD6, 0xD9}}, {U'\u1EEA', {0xD6, 0xD8}}, {U'\u1EEC', {0xD6, 0xDB}}, {U'\u1EEE', {0xD6, 0xD5}}, {U'\u1EF0', {0xD6, 0xCF}},
      // y
      {U'\u00FD', {U'y', 0xF9}}, {U'\u1EF3', {U'y', 0xF8}}, {U'\u1EF7', {U'y', 0xFB}}, {U'\u1EF9', {U'y', 0xF5}}, {U'\u1EF5', {U'y', 0xEE}},
      {U'\u00DD', {U'Y', 0xD9}}, {U'\u1EF2', {U'Y', 0xD8}}, {U'\u1EF6', {U'Y', 0xDB}}, {U'\u1EF8', {U'Y', 0xD5}}, {U'\u1EF4', {U'Y', 0xCE}},
  };
  return m;
}

}  // namespace keypod::tables
