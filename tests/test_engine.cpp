#include "keypod_core.hpp"
#include "keypod_api.h"
#include "../platform/linux/x11_timing.hpp"
#include "../platform/linux/x11_pending.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace keypod;

namespace {

int g_pass = 0;
int g_fail = 0;

// Mô phỏng màn hình soạn thảo nhận kết quả backspace + text UTF-8 từ Engine
std::string simulate_typing(Engine& eng, const std::string& keys) {
  std::string screen;
  auto pop_utf8 = [&](int count) {
    while (count-- > 0 && !screen.empty()) {
      while (!screen.empty() && (static_cast<unsigned char>(screen.back()) & 0xC0) == 0x80) {
        screen.pop_back();
      }
      if (!screen.empty()) screen.pop_back();
    }
  };

  for (char ch : keys) {
    if (ch == '\b') {
      auto r = eng.process_backspace();
      if (r.handled) {
        pop_utf8(r.backspace_count);
        screen += r.text;
      } else {
        pop_utf8(1);
      }
    } else if (ch == '\x1b') {
      auto r = eng.restore_raw();
      if (r.handled) {
        pop_utf8(r.backspace_count);
        screen += r.text;
      }
    } else {
      auto r = eng.process_char(ch);
      if (r.handled) {
        pop_utf8(r.backspace_count);
        screen += r.text;
      } else {
        screen.push_back(ch);
      }
    }
  }
  return screen;
}

void expect_eq(const std::string& name, const std::string& got, const std::string& want) {
  if (got == want) {
    ++g_pass;
    std::cout << "  [OK] " << name << "\n";
  } else {
    ++g_fail;
    std::cerr << "  [FAIL] " << name << "\n"
              << "    got : \"" << got << "\"\n"
              << "    want: \"" << want << "\"\n";
  }
}

void expect_true(const std::string& name, bool cond) {
  if (cond) {
    ++g_pass;
    std::cout << "  [OK] " << name << "\n";
  } else {
    ++g_fail;
    std::cerr << "  [FAIL] " << name << "\n";
  }
}

}  // namespace

int main() {
  std::cout << "=== KeyPod Core Engine Tests ===\n";

  {
    const auto fast = X11Timing::select("fcitx", "@im=fcitx", nullptr);
    const auto compat = X11Timing::select("ibus", "@im=fcitx", nullptr);
    assert(fast.before_ms(false, true) == 0);
    assert(fast.before_ms(true, true) == 0);
    assert(compat.before_ms(true, true) == 20 && compat.before_ms(false, true) == 14);
    assert(X11Timing::select(nullptr, "@im=fcitx", nullptr).fast);
    assert(!X11Timing::select("fcitx", nullptr, "compat").fast);
    assert(!X11Timing::select(nullptr, nullptr, nullptr).fast);
    Engine eng;
    expect_eq("Telex: dấu ở cuối từ trước Space", simulate_typing(eng, "nhaapj cais "), "nhập cái ");
    expect_eq("Telex: đặt dấu sớm, giữ khoảng trắng", simulate_typing(eng, "nhaajp  casi "), "nhập  cái ");
  }

  // Physical keys arrive before the XRecord callback. Exercise every
  // possible grouping of the keystrokes into batches of available events.
  {
    Config cfg;
    cfg.method = InputMethod::VNI;
    auto check = [&](const std::string& keys, const std::string& expected) {
      for (unsigned mask = 0; mask < (1u << (keys.size() - 1)); ++mask) {
        Engine engine(cfg);
        PendingEdit edit;
        std::u32string screen;
        for (size_t i = 0; i < keys.size(); ++i) {
          char ch = keys[i];
          if (ch == '\b') {
            screen.pop_back();
            edit.backspace(engine.process_backspace());
          } else {
            screen.push_back(ch);
            edit.type(ch, engine.process_char(ch));
          }
          if (i + 1 == keys.size() || (mask & (1u << i))) {
            if (edit.erase < 0 || size_t(edit.erase) > screen.size()) return false;
            screen.resize(screen.size() - edit.erase);
            screen += edit.suffix;
            edit = {};
          }
        }
        std::string actual;
        for (auto cp : screen) tables::append_utf8(actual, cp);
        if (actual != expected) return false;
      }
      return true;
    };
    expect_true("X11 VNI: giữ số đầu và đặt dấu", check("2minh2 ", "2mình "));
    expect_true("X11 VNI: số đầu, dấu sớm", check("12min2h ", "12mình "));
    expect_true("X11 VNI: giữ mã và số", check("2FA1 3D9 2a1 ", "2FA1 3D9 2a1 "));
    expect_true("X11 VNI: người, dấu sớm trước Space", check("ngu7o2i ", "người "));
    expect_true("X11 VNI: rượu trước dấu câu", check("ru7ou5,", "rượu,"));
    expect_true("X11 VNI: phím cuối đến sát dấu", check("min2h ", "mình "));
    expect_true("X11 VNI: dấu cuối và từ tiếp theo", check("minh2 go4 ", "mình gõ "));
    expect_true("X11 VNI: sửa rồi gõ tiếp", check("min2g\bh ", "mình "));
    expect_true("X11 VNI: nhập", check("nha6p5 ", "nhập "));
    expect_true("X11 VNI: cứ", check("cu71 ", "cứ "));
    expect_true("X11 VNI: kiểm tra", check("kie6m3 tra ", "kiểm tra "));
    expect_true("X11 VNI: Backspace", check("cu71x\b  ", "cứ  "));
  }

  // 1. Telex cơ bản & bỏ dấu tự do
  {
    Engine eng;
    expect_eq("Telex: ươi, ươu", simulate_typing(eng, "nguwoif ruwouj "), "người rượu ");
    expect_eq("Telex: Tiếng Việt", simulate_typing(eng, "Tieengs Vieetj "), "Tiếng Việt ");
    expect_eq("Telex: Cộng hòa (dấu mới)", simulate_typing(eng, "Coongj hoaf "), "Cộng hoà ");
    expect_eq("Telex: được / thương / hướng", simulate_typing(eng, "dduowcj thuowng huowngs "), "được thương hướng ");
    expect_eq("Telex: gõ tắt tuwong -> tương", simulate_typing(eng, "tuwong dduwocj "), "tương được ");
    expect_eq("Telex: qu + ơ -> quơ (không thành qươ)", simulate_typing(eng, "quow quys "), "quơ quý ");
    expect_eq("Telex: gi + nguyên âm (gì, giữa, giếng)", simulate_typing(eng, "gif giuwax gieengs "), "gì giữa giếng ");
    expect_eq("Telex: chữ w độc lập -> ư", simulate_typing(eng, "twf ngw "), "từ ngư ");
    expect_eq("Telex: hoa cả từ", simulate_typing(eng, "DDIEENJ BIEEN PHUR "), "ĐIỆN BIÊN PHỦ ");
    expect_eq("Telex: dấu z xóa dấu", simulate_typing(eng, "tieengsz "), "tiêng ");
    expect_eq("Telex: nguyên âm 3 & phụ âm cuối", simulate_typing(eng, "ngoawnf ngoeof khuyru "), "ngoằn ngoèo khuỷu ");
    expect_eq("Telex: ưu đãi & yêu", simulate_typing(eng, "uwu ddaix yeeu "), "ưu đãi yêu ");
  }

  // 2. Đặt dấu kiểu cũ vs kiểu mới
  {
    Config old_cfg;
    old_cfg.modern_tone = false;
    Engine eng(old_cfg);
    expect_eq("Dấu kiểu cũ: hòa khỏe thúy", simulate_typing(eng, "hoaf khoer thuys "), "hòa khỏe thúy ");
    expect_eq("Dấu kiểu cũ có phụ âm cuối: hoàn tuyến", simulate_typing(eng, "hoanf tuyeens "), "hoàn tuyến ");

    Config new_cfg;
    new_cfg.modern_tone = true;
    Engine eng2(new_cfg);
    expect_eq("Dấu kiểu mới: hoà khoẻ thuý", simulate_typing(eng2, "hoaf khoer thuys "), "hoà khoẻ thuý ");
  }

  // 3. Gõ lặp hoàn tác (double-key undo)
  {
    Engine eng;
    expect_eq("Hoàn tác: aaa -> aa, ooo -> oo, ddd -> dd", simulate_typing(eng, "aaa ooo ddd "), "aa oo dd ");
    expect_eq("Hoàn tác: ww -> w, www -> ww", simulate_typing(eng, "ww www "), "w ww ");
    expect_eq("Hoàn tác dấu: ass -> as", simulate_typing(eng, "ass "), "as ");
  }

  // 4. VNI đầy đủ
  {
    Config vni_cfg;
    vni_cfg.method = InputMethod::VNI;
    Engine eng(vni_cfg);
    expect_eq("VNI: đổi dấu cùng tiền tố UTF-8", simulate_typing(eng, "a12 e615 o612 "), "à ệ ồ ");
    expect_eq("VNI: gõ sau Backspace", simulate_typing(eng, "minx\bh2 "), "mình ");
    expect_eq("VNI: câu mẫu", simulate_typing(eng, "minh2 d9ang muo6n1 hoi3 "), "mình đang muốn hỏi ");
    expect_eq("VNI: ươi, ươu, nhiều thứ tự gõ", simulate_typing(eng, "ngu7oi2 nguoi72 ngu7o7i2 tu7oi cu7oi2 ru7ou5 "),
              "người người người tươi cười rượu ");
    expect_eq("VNI: Tiếng Việt Nam", simulate_typing(eng, "Tie6ng1 Vie6t5 Nam "), "Tiếng Việt Nam ");
    expect_eq("VNI: được / ăn / đ", simulate_typing(eng, "d9uo7c5 a8n "), "được ăn ");
    expect_eq("VNI: viết tắt đc / đ / đt / đk không bị bung số", simulate_typing(eng, "d9c d9 d9t d9k "), "đc đ đt đk ");
    expect_eq("VNI: dấu 0 xóa dấu", simulate_typing(eng, "vie6t50 "), "viêt ");
    expect_eq("VNI: lặp số hoàn tác a11 -> a1", simulate_typing(eng, "a11 "), "a1 ");
  }

  // 5. Tự động khôi phục từ tiếng Anh khi sai chính tả tiếng Việt
  {
    Engine eng;
    expect_eq("Tự khôi phục tiếng Anh: windows software browser", simulate_typing(eng, "windows software browser "), "windows software browser ");
    expect_eq("Tự khôi phục tiếng Anh: word class server system", simulate_typing(eng, "word class server system "), "word class server system ");
    expect_eq("Tự khôi phục tiếng Anh: press user workflow", simulate_typing(eng, "press user workflow "), "press user workflow ");
  }

  // 6. Backspace thông minh & Esc khôi phục thô
  {
    Config old_cfg;
    old_cfg.modern_tone = false;
    Engine eng(old_cfg);
    // "hoàn" xóa 'n' trong kiểu cũ → "hòa"
    expect_eq("Backspace dịch lại dấu (hoàn - n -> hòa)", simulate_typing(eng, "hoanf\b "), "hòa ");
    expect_eq("Esc khôi phục phím thô", simulate_typing(eng, "tieengs\x1b "), "tieengs ");
  }

  // 7. Gõ tắt (Macro) hỗ trợ chữ hoa
  {
    Config cfg;
    cfg.macros["vn"] = "Việt Nam";
    cfg.macros["tphcm"] = "TP. Hồ Chí Minh";
    Engine eng(cfg);
    expect_eq("Macro: vn -> Việt Nam", simulate_typing(eng, "vn "), "Việt Nam ");
    expect_eq("Macro: VN -> VIỆT NAM", simulate_typing(eng, "VN "), "VIỆT NAM ");
    expect_eq("Macro: tphcm -> TP. Hồ Chí Minh", simulate_typing(eng, "tphcm."), "TP. Hồ Chí Minh.");
    expect_eq("Macro chặn tên miền .vn + Space", simulate_typing(eng, "tttn.tdtu.edu.vn "), "tttn.tdtu.edu.vn ");
    expect_eq("Macro chặn tên miền .vn + /", simulate_typing(eng, "tttn.tdtu.edu.vn/"), "tttn.tdtu.edu.vn/");
    expect_eq("Macro chặn đường dẫn vn/", simulate_typing(eng, "vn/home "), "vn/home ");
    expect_eq("Macro chặn email user@vn ", simulate_typing(eng, "user@vn "), "user@vn ");
  }

  // 8. Chuyển mã 2 chiều Unicode <-> TCVN3 <-> VNI-Windows
  {
    std::string sample = "Cộng hòa xã hội chủ nghĩa Việt Nam — Độc lập";
    std::string tcvn = Engine::convert_text(sample, Charset::Unicode, Charset::TCVN3);
    std::string back_from_tcvn = Engine::convert_text(tcvn, Charset::TCVN3, Charset::Unicode);
    expect_true("TCVN3 khác Unicode", tcvn != sample);
    expect_eq("TCVN3 -> Unicode giữ nguyên nghĩa (lowercase dấu TCVN3)", back_from_tcvn, sample);

    std::string vni = Engine::convert_text(sample, Charset::Unicode, Charset::VNIWindows);
    std::string back_from_vni = Engine::convert_text(vni, Charset::VNIWindows, Charset::Unicode);
    expect_true("VNI-Windows khác Unicode", vni != sample);
    expect_eq("VNI-Windows -> Unicode khớp 100%", back_from_vni, sample);
  }

  // 9. Đọc / ghi cấu hình INI + C ABI
  {
    auto tmp = std::filesystem::temp_directory_path() / "keypod_test_config.ini";
    KeyPodEngine* c_eng = keypod_create();
    KeyPodConfig c_cfg{};
    keypod_get_config(c_eng, &c_cfg);
    c_cfg.method = 1; // VNI
    c_cfg.modern_tone = 0;
    keypod_set_config(c_eng, &c_cfg);
    keypod_set_macro(c_eng, "kp", "KeyPod");
    expect_true("C ABI save_config_file", keypod_save_config_file(c_eng, tmp.string().c_str()) == 1);
    keypod_destroy(c_eng);

    KeyPodEngine* c_eng2 = keypod_create();
    expect_true("C ABI load_config_file", keypod_load_config_file(c_eng2, tmp.string().c_str()) == 1);
    KeyPodConfig loaded{};
    keypod_get_config(c_eng2, &loaded);
    expect_true("C ABI loaded method == VNI", loaded.method == 1);
    expect_true("C ABI loaded modern_tone == 0", loaded.modern_tone == 0);
    keypod_destroy(c_eng2);
    std::filesystem::remove(tmp);
  }

  std::cout << "\nTổng kết: " << g_pass << " đạt, " << g_fail << " lỗi.\n";
  return g_fail == 0 ? 0 : 1;
}
