#ifndef KEYPOD_API_H
#define KEYPOD_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(KEYPOD_BUILD_DLL)
  #define KEYPOD_EXPORT __declspec(dllexport)
#elif defined(_WIN32) && defined(KEYPOD_USE_DLL)
  #define KEYPOD_EXPORT __declspec(dllimport)
#elif defined(__GNUC__) || defined(__clang__)
  #define KEYPOD_EXPORT __attribute__((visibility("default")))
#else
  #define KEYPOD_EXPORT
#endif

typedef struct KeyPodEngine KeyPodEngine;

typedef struct KeyPodResult {
  int32_t handled;
  int32_t backspace_count;
  char text[512];
} KeyPodResult;

typedef struct KeyPodConfig {
  int32_t enabled;
  int32_t method;               /* 0 = Telex, 1 = VNI */
  int32_t charset;              /* 0 = Unicode, 1 = TCVN3, 2 = VNI-Windows */
  int32_t modern_tone;          /* 1 = oà/uý, 0 = òa/úy */
  int32_t spell_check;
  int32_t auto_restore_english;
  int32_t free_tone;
  int32_t telex_w_as_u_horn;
  int32_t macro_enabled;
  int32_t auto_start;
  int32_t per_app_mode;
} KeyPodConfig;

KEYPOD_EXPORT KeyPodEngine* keypod_create(void);
KEYPOD_EXPORT void keypod_destroy(KeyPodEngine* eng);
KEYPOD_EXPORT void keypod_reset(KeyPodEngine* eng);

KEYPOD_EXPORT void keypod_get_config(KeyPodEngine* eng, KeyPodConfig* out_cfg);
KEYPOD_EXPORT void keypod_set_config(KeyPodEngine* eng, const KeyPodConfig* cfg);
KEYPOD_EXPORT int32_t keypod_load_config_file(KeyPodEngine* eng, const char* path);
KEYPOD_EXPORT int32_t keypod_save_config_file(KeyPodEngine* eng, const char* path);
KEYPOD_EXPORT void keypod_set_macro(KeyPodEngine* eng, const char* key, const char* value);
KEYPOD_EXPORT void keypod_clear_macros(KeyPodEngine* eng);

KEYPOD_EXPORT KeyPodResult keypod_process_char(KeyPodEngine* eng, char ch);
KEYPOD_EXPORT KeyPodResult keypod_process_backspace(KeyPodEngine* eng);
KEYPOD_EXPORT KeyPodResult keypod_process_word_break(KeyPodEngine* eng, char delimiter);
KEYPOD_EXPORT KeyPodResult keypod_restore_raw(KeyPodEngine* eng);

KEYPOD_EXPORT int32_t keypod_current_word(KeyPodEngine* eng, char* buf, int32_t buf_len);
KEYPOD_EXPORT int32_t keypod_convert_text(
    const char* input, int32_t from_charset, int32_t to_charset,
    char* out_buf, int32_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* KEYPOD_API_H */
