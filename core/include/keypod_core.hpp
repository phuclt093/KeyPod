#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace keypod {

enum class InputMethod : uint8_t {
  Telex = 0,
  VNI = 1,
};

enum class Charset : uint8_t {
  Unicode = 0,
  TCVN3 = 1,
  VNIWindows = 2,
};

struct Config {
  bool enabled = true;                 // true = Tiếng Việt (V), false = Tiếng Anh (E)
  InputMethod method = InputMethod::Telex;
  Charset charset = Charset::Unicode;
  bool modern_tone = true;             // true = oà/uý (kiểu mới), false = òa/úy (kiểu cũ)
  bool spell_check = true;             // Kiểm tra chính tả tiếng Việt
  bool auto_restore_english = true;    // Tự khôi phục từ tiếng Anh khi sai vần tiếng Việt
  bool free_tone = true;               // Cho phép bỏ dấu tự do ở cuối từ
  bool telex_w_as_u_horn = true;       // Gõ 'w' độc lập thành 'ư' trong Telex
  bool macro_enabled = true;           // Bật bảng gõ tắt
  bool auto_start = true;              // Khởi động cùng hệ điều hành
  bool per_app_mode = true;            // Ghi nhớ chế độ V/E theo từng ứng dụng
  std::unordered_map<std::string, std::string> macros;
};

struct KeyResult {
  bool handled = false;       // true nếu bộ gõ đã xử lý phím và muốn thay thế văn bản
  int backspace_count = 0;    // số ký tự (codepoint) cần xóa trước khi chèn text
  std::string text;           // chuỗi UTF-8 cần chèn (Unicode / TCVN3 / VNI-Windows)
};

class Engine {
 public:
  Engine();
  explicit Engine(const Config& cfg);

  void set_config(const Config& cfg);
  const Config& config() const { return cfg_; }
  Config& config_mut() { return cfg_; }

  void set_enabled(bool on);
  bool enabled() const { return cfg_.enabled; }
  void toggle_enabled();

  void reset();

  /** Xử lý một ký tự ASCII in được (0x20..0x7E). */
  KeyResult process_char(char ch);

  /** Xử lý phím Backspace (xóa 1 ký tự trong từ đang gõ). */
  KeyResult process_backspace();

  /** Xử lý phím điều khiển kết thúc từ (Enter, Tab, mũi tên...). */
  KeyResult process_word_break(char delimiter = 0);

  /** Nhấn Esc: khôi phục ngay về chuỗi phím thô chưa biến đổi nếu từ đang có dấu. */
  KeyResult restore_raw();

  /** Chuỗi hiển thị hiện tại của từ đang gõ (theo charset cấu hình). */
  std::string current_word() const;

  /** Chuỗi Unicode hiện tại của từ đang gõ. */
  std::string current_unicode() const;

  /** Chuỗi phím ASCII thô của từ đang gõ. */
  const std::string& raw_keys() const { return raw_keys_; }

  /** Chuyển đổi văn bản UTF-8 giữa các bảng mã Unicode / TCVN3 / VNI-Windows. */
  static std::string convert_text(const std::string& input, Charset from, Charset to);

  /** Kiểm tra một từ Unicode có hợp lệ về chính tả tiếng Việt không. */
  static bool is_valid_vietnamese_word(const std::string& utf8_word);

 private:
  struct Letter {
    char base = 0;       // 'a'..'z' (hoặc ký tự gốc)
    bool upper = false;
    uint8_t mod = 0;     // 0=none, 1=circumflex(âêô), 2=breve(ă), 3=horn(ơư), 4=stroke(đ)
    uint8_t tone = 0;    // 0=none, 1=sắc, 2=huyền, 3=hỏi, 4=ngã, 5=nặng
    bool from_w = false; // true nếu chữ 'ư' này được tạo từ phím 'w' độc lập (để ww -> w)
  };

  Config cfg_;
  std::vector<Letter> letters_;
  std::string raw_keys_;
  bool modified_ = false;
  bool raw_locked_ = false;  // người dùng vừa hoàn tác bằng gõ lặp → ngừng biến đổi từ này
  std::string last_rendered_; // chuỗi đã xuất ra màn hình lần gần nhất
  char prev_delimiter_ = 0;  // ký tự phân tách ngay trước từ hiện tại (để chặn macro trong URL/đường dẫn)

  bool try_apply_telex(char ch);
  bool try_apply_vni(char ch);
  bool apply_tone(uint8_t tone);
  bool remove_tone();
  bool apply_circumflex(char target);
  bool apply_breve();
  bool apply_horn(char target_hint);
  bool apply_stroke();
  void reposition_tone();
  int pick_tone_index() const;
  bool check_current_spelling(bool final_check) const;
  bool is_onset_obviously_foreign() const;
  std::string render_unicode() const;
  std::string render_encoded() const;
  KeyResult diff_update();
  KeyResult commit_and_reset(char delimiter);
};

/** Đọc / ghi cấu hình INI chuẩn đa nền tảng. */
std::string default_config_path();
Config load_config(const std::string& path = "");
bool save_config(const Config& cfg, const std::string& path = "");

}  // namespace keypod
