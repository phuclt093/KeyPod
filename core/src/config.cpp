#include "keypod_core.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace keypod {

std::string default_config_path() {
#if defined(_WIN32)
  const char* appdata = std::getenv("APPDATA");
  std::filesystem::path base = appdata && *appdata ? std::filesystem::path(appdata) : std::filesystem::path(".");
  return (base / "KeyPod" / "config.ini").string();
#elif defined(__APPLE__)
  const char* home = std::getenv("HOME");
  std::filesystem::path base = home && *home ? std::filesystem::path(home) : std::filesystem::path(".");
  return (base / "Library" / "Application Support" / "KeyPod" / "config.ini").string();
#else
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  if (xdg && *xdg) {
    return (std::filesystem::path(xdg) / "keypod" / "config.ini").string();
  }
  const char* home = std::getenv("HOME");
  std::filesystem::path base = home && *home ? std::filesystem::path(home) : std::filesystem::path(".");
  return (base / ".config" / "keypod" / "config.ini").string();
#endif
}

namespace {

std::string trim_str(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

}  // namespace

Config load_config(const std::string& path_arg) {
  Config cfg;
  const std::string path = path_arg.empty() ? default_config_path() : path_arg;
  std::ifstream f(path);
  if (!f.is_open()) {
    cfg.macros["vn"] = "Việt Nam";
    return cfg;
  }
  std::string section;
  std::string line;
  while (std::getline(f, line)) {
    std::string t = trim_str(line);
    if (t.empty() || t[0] == '#' || t[0] == ';') continue;
    if (t.front() == '[' && t.back() == ']') {
      section = trim_str(t.substr(1, t.size() - 2));
      continue;
    }
    auto eq = t.find('=');
    if (eq == std::string::npos) continue;
    std::string k = trim_str(t.substr(0, eq));
    std::string v = trim_str(t.substr(eq + 1));
    if (section == "macros") {
      if (!k.empty()) cfg.macros[k] = v;
      continue;
    }
    auto to_bool = [](const std::string& s) {
      return s == "1" || s == "true" || s == "yes" || s == "on";
    };
    if (k == "enabled") cfg.enabled = to_bool(v);
    else if (k == "method") cfg.method = (v == "vni" || v == "1") ? InputMethod::VNI : InputMethod::Telex;
    else if (k == "charset") {
      if (v == "tcvn3" || v == "1") cfg.charset = Charset::TCVN3;
      else if (v == "vni" || v == "vni-windows" || v == "2") cfg.charset = Charset::VNIWindows;
      else cfg.charset = Charset::Unicode;
    } else if (k == "modern_tone") cfg.modern_tone = to_bool(v);
    else if (k == "spell_check") cfg.spell_check = to_bool(v);
    else if (k == "auto_restore_english") cfg.auto_restore_english = to_bool(v);
    else if (k == "free_tone") cfg.free_tone = to_bool(v);
    else if (k == "telex_w_as_u_horn") cfg.telex_w_as_u_horn = to_bool(v);
    else if (k == "macro_enabled") cfg.macro_enabled = to_bool(v);
    else if (k == "auto_start") cfg.auto_start = to_bool(v);
    else if (k == "per_app_mode") cfg.per_app_mode = to_bool(v);
  }
  return cfg;
}

bool save_config(const Config& cfg, const std::string& path_arg) {
  const std::string path = path_arg.empty() ? default_config_path() : path_arg;
  std::error_code ec;
  std::filesystem::path p(path);
  if (p.has_parent_path()) {
    std::filesystem::create_directories(p.parent_path(), ec);
  }
  std::ofstream f(path, std::ios::trunc);
  if (!f.is_open()) return false;
  f << "# Cấu hình KeyPod — Bộ gõ tiếng Việt mã nguồn mở (MIT)\n";
  f << "[general]\n";
  f << "enabled=" << (cfg.enabled ? "1" : "0") << "\n";
  f << "method=" << (cfg.method == InputMethod::VNI ? "vni" : "telex") << "\n";
  f << "charset=" << (cfg.charset == Charset::TCVN3 ? "tcvn3" : (cfg.charset == Charset::VNIWindows ? "vni" : "unicode")) << "\n";
  f << "modern_tone=" << (cfg.modern_tone ? "1" : "0") << "\n";
  f << "spell_check=" << (cfg.spell_check ? "1" : "0") << "\n";
  f << "auto_restore_english=" << (cfg.auto_restore_english ? "1" : "0") << "\n";
  f << "free_tone=" << (cfg.free_tone ? "1" : "0") << "\n";
  f << "telex_w_as_u_horn=" << (cfg.telex_w_as_u_horn ? "1" : "0") << "\n";
  f << "macro_enabled=" << (cfg.macro_enabled ? "1" : "0") << "\n";
  f << "auto_start=" << (cfg.auto_start ? "1" : "0") << "\n";
  f << "per_app_mode=" << (cfg.per_app_mode ? "1" : "0") << "\n";
  f << "\n[macros]\n";
  for (const auto& kv : cfg.macros) {
    f << kv.first << "=" << kv.second << "\n";
  }
  return f.good();
}

}  // namespace keypod
