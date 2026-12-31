// Drive the real X11 replacement path with a pipe instead of a desktop.
// Queue a physical character during XQueryKeymap, just before BackSpace.
#define main keypod_x11_main
#include "../platform/linux/keypod_x11.cpp"
#undef main
#include <cassert>
#include <unistd.h>

static std::u32string screen;
static int events[2];
static char arriving;

extern "C" int XConnectionNumber(Display*) { return events[0]; }
extern "C" int XPending(Display*) { return 0; }
extern "C" int XFlush(Display*) { return 0; }
extern "C" KeySym* XGetKeyboardMapping(Display*, KeyCode, int, int* count) {
  *count = 1;
  auto row = static_cast<KeySym*>(std::malloc(sizeof(KeySym)));
  *row = cp_to_x11_keysym(U'ì');
  return row;
}
extern "C" int XQueryKeymap(Display*, char keys[32]) {
  std::memset(keys, 0, 32);
  if (arriving) {
    screen += arriving;
    if (write(events[1], &arriving, 1) != 1) std::abort();
    arriving = 0;
  }
  return 1;
}
extern "C" int XTestFakeKeyEvent(Display*, unsigned int kc, Bool press, unsigned long) {
  if (press) {
    if (kc == g_bs_kc) screen.pop_back();
    else screen += kc == 190 ? U'ì' : char32_t(kc);
  }
  return 1;
}

int main() {
  if (pipe(events)) return 1;
  g_bs_kc = 8;
  g_spare_slots.push_back({190, cp_to_x11_keysym(U'ì'), 0});
  for (int i = 32; i < 127; ++i) g_ascii_map[i].kc = i;
  keypod::Config cfg;
  cfg.method = keypod::InputMethod::VNI;
  g_engine.set_config(cfg);
  for (char ch : std::string("min2")) {
    screen += ch;
    pending.type(ch, g_engine.process_char(ch));
  }
  bool retry = false;
  for (char next : std::string("h a")) {
    arriving = next;
    if (flush_pending(retry)) return 1;
    char ch;
    if (read(events[0], &ch, 1) != 1 || ch != next) return 1;
    pending.type(ch, g_engine.process_char(ch));
    retry = true;
  }
  if (screen != U"min2h a" || !flush_pending(retry) || screen != U"mình a") return 1;
  std::cout << "  [OK] X11: delayed h, space and next word (" << (timing.fast ? "fast" : "compat") << ")\n";
}
