#include "keypod_api.h"
#include "keypod_core.hpp"
#include <cstring>

struct KeyPodEngine {
  keypod::Engine impl;
};

namespace {

KeyPodResult to_c_result(const keypod::KeyResult& r) {
  KeyPodResult out{};
  out.handled = r.handled ? 1 : 0;
  out.backspace_count = r.backspace_count;
  size_t n = r.text.size();
  if (n >= sizeof(out.text)) n = sizeof(out.text) - 1;
  if (n > 0) std::memcpy(out.text, r.text.data(), n);
  out.text[n] = '\0';
  return out;
}

}  // namespace

extern "C" {

KeyPodEngine* keypod_create(void) {
  return new KeyPodEngine();
}

void keypod_destroy(KeyPodEngine* eng) {
  delete eng;
}

void keypod_reset(KeyPodEngine* eng) {
  if (eng) eng->impl.reset();
}

void keypod_get_config(KeyPodEngine* eng, KeyPodConfig* out_cfg) {
  if (!eng || !out_cfg) return;
  const auto& c = eng->impl.config();
  out_cfg->enabled = c.enabled ? 1 : 0;
  out_cfg->method = static_cast<int32_t>(c.method);
  out_cfg->charset = static_cast<int32_t>(c.charset);
  out_cfg->modern_tone = c.modern_tone ? 1 : 0;
  out_cfg->spell_check = c.spell_check ? 1 : 0;
  out_cfg->auto_restore_english = c.auto_restore_english ? 1 : 0;
  out_cfg->free_tone = c.free_tone ? 1 : 0;
  out_cfg->telex_w_as_u_horn = c.telex_w_as_u_horn ? 1 : 0;
  out_cfg->macro_enabled = c.macro_enabled ? 1 : 0;
  out_cfg->auto_start = c.auto_start ? 1 : 0;
  out_cfg->per_app_mode = c.per_app_mode ? 1 : 0;
}

void keypod_set_config(KeyPodEngine* eng, const KeyPodConfig* cfg) {
  if (!eng || !cfg) return;
  keypod::Config next = eng->impl.config();
  next.enabled = cfg->enabled != 0;
  next.method = cfg->method == 1 ? keypod::InputMethod::VNI : keypod::InputMethod::Telex;
  next.charset = cfg->charset == 1 ? keypod::Charset::TCVN3
               : (cfg->charset == 2 ? keypod::Charset::VNIWindows : keypod::Charset::Unicode);
  next.modern_tone = cfg->modern_tone != 0;
  next.spell_check = cfg->spell_check != 0;
  next.auto_restore_english = cfg->auto_restore_english != 0;
  next.free_tone = cfg->free_tone != 0;
  next.telex_w_as_u_horn = cfg->telex_w_as_u_horn != 0;
  next.macro_enabled = cfg->macro_enabled != 0;
  next.auto_start = cfg->auto_start != 0;
  next.per_app_mode = cfg->per_app_mode != 0;
  eng->impl.set_config(next);
}

int32_t keypod_load_config_file(KeyPodEngine* eng, const char* path) {
  if (!eng) return 0;
  auto cfg = keypod::load_config(path ? std::string(path) : std::string());
  eng->impl.set_config(cfg);
  return 1;
}

int32_t keypod_save_config_file(KeyPodEngine* eng, const char* path) {
  if (!eng) return 0;
  return keypod::save_config(eng->impl.config(), path ? std::string(path) : std::string()) ? 1 : 0;
}

void keypod_set_macro(KeyPodEngine* eng, const char* key, const char* value) {
  if (!eng || !key || !*key) return;
  if (!value || !*value) eng->impl.config_mut().macros.erase(key);
  else eng->impl.config_mut().macros[key] = value;
}

void keypod_clear_macros(KeyPodEngine* eng) {
  if (eng) eng->impl.config_mut().macros.clear();
}

KeyPodResult keypod_process_char(KeyPodEngine* eng, char ch) {
  if (!eng) return KeyPodResult{};
  return to_c_result(eng->impl.process_char(ch));
}

KeyPodResult keypod_process_backspace(KeyPodEngine* eng) {
  if (!eng) return KeyPodResult{};
  return to_c_result(eng->impl.process_backspace());
}

KeyPodResult keypod_process_word_break(KeyPodEngine* eng, char delimiter) {
  if (!eng) return KeyPodResult{};
  return to_c_result(eng->impl.process_word_break(delimiter));
}

KeyPodResult keypod_restore_raw(KeyPodEngine* eng) {
  if (!eng) return KeyPodResult{};
  return to_c_result(eng->impl.restore_raw());
}

int32_t keypod_current_word(KeyPodEngine* eng, char* buf, int32_t buf_len) {
  if (!eng || !buf || buf_len <= 0) return 0;
  std::string w = eng->impl.current_word();
  int32_t n = static_cast<int32_t>(w.size());
  if (n >= buf_len) n = buf_len - 1;
  if (n > 0) std::memcpy(buf, w.data(), static_cast<size_t>(n));
  buf[n] = '\0';
  return n;
}

int32_t keypod_convert_text(
    const char* input, int32_t from_charset, int32_t to_charset,
    char* out_buf, int32_t out_len) {
  if (!input || !out_buf || out_len <= 0) return 0;
  auto to_cs = [](int32_t v) {
    return v == 1 ? keypod::Charset::TCVN3 : (v == 2 ? keypod::Charset::VNIWindows : keypod::Charset::Unicode);
  };
  std::string res = keypod::Engine::convert_text(input, to_cs(from_charset), to_cs(to_charset));
  int32_t n = static_cast<int32_t>(res.size());
  if (n >= out_len) n = out_len - 1;
  if (n > 0) std::memcpy(out_buf, res.data(), static_cast<size_t>(n));
  out_buf[n] = '\0';
  return n;
}

}  // extern "C"
