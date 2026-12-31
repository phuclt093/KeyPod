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
static int remaps, syncs, queries;

extern "C" int XChangeKeyboardMapping(Display*, int, int, KeySym*, int) {
  ++remaps;
  return 1;
}
extern "C" int XSync(Display*, Bool) { ++syncs; return 1; }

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
  ++queries;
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

extern "C" void XRecordFreeData(XRecordInterceptData*) {}
extern "C" KeySym XkbKeycodeToKeysym(Display*, KeyCode kc, int, int) {
  switch (kc) {
    case 37: return XK_Control_L;
    case 50: return XK_Shift_L;
    case 64: return XK_Alt_L;
    case 52: return XK_z;
    default: return XK_KP_Down;
  }
}

static void send_event(int type, KeyCode kc) {
  xEvent ev{};
  ev.u.u.type = type;
  ev.u.u.detail = kc;
  XRecordInterceptData data{};
  data.category = XRecordFromServer;
  data.data = reinterpret_cast<unsigned char*>(&ev);
  process_record(nullptr, &data);
}
extern "C" Bool XkbLookupKeySym(Display*, KeyCode, unsigned int state, unsigned int*, KeySym* ks) {
  *ks = (state & Mod2Mask) ? XK_KP_2 : XK_KP_Down;
  return True;
}

int main() {
  if (pipe(events)) return 1;
  g_bs_kc = 8;
  g_spare_slots.push_back({190, cp_to_x11_keysym(U'ì'), 0});
  for (int i = 32; i < 127; ++i) g_ascii_map[i].kc = i;
  keypod::Config cfg;
  cfg.method = keypod::InputMethod::VNI;
  g_engine.set_config(cfg);
  for (int state : {0, Mod2Mask}) {
    reset_input();
    for (char ch : std::string("minh")) g_engine.process_char(ch);
    xEvent ev{};
    ev.u.u.type = KeyPress;
    ev.u.u.detail = 88;
    ev.u.keyButtonPointer.state = state;
    XRecordInterceptData data{};
    data.category = XRecordFromServer;
    data.data = reinterpret_cast<unsigned char*>(&ev);
    process_record(nullptr, &data);
    if (g_engine.current_word() != (state ? "mình" : "")) return 1;
  }
  reset_input();
  std::cout << "  [OK] X11 keypad 2 and Down\n";
  for (char ch : std::string("min2")) {
    screen += ch;
    pending.type(ch, g_engine.process_char(ch));
  }
  char queued;
  if (write(events[1], "h", 1) != 1 || !input_waiting_for_pending_edit()) return 1;
  if (read(events[0], &queued, 1) != 1 || input_waiting_for_pending_edit()) return 1;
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

  // Force a cache miss. Check synchronization before any deletion, even
  // when a new physical key arrives while the mapping is changing.
  g_spare_slots.front().sym = NoSymbol;
  queries = 0;
  arriving = 'x';
  if (send_replacement(1, "ì", false)) return 1;
  if (screen != U"mình ax" || remaps != 1 || queries != 1 ||
      syncs != (timing.fast ? 0 : 1)) return 1;
  std::cout << "  [OK] X11 remap: queries=" << queries << ", syncs=" << syncs << "\n";

  // Use an isolated settings file. Never toggle the user's real input mode.
  auto tmp = std::filesystem::temp_directory_path() / ("keypod-mode-" + std::to_string(getpid()));
  if (!std::filesystem::create_directory(tmp)) return 1;
  g_cfg_path = (tmp / "config.ini").string();
  save_config_now();
  send_event(KeyPress, 37);
  send_event(KeyPress, 50);
  send_event(ButtonPress, 1);
  send_event(KeyRelease, 50);
  send_event(KeyRelease, 37);
  if (!g_engine.enabled()) return 1;
  for (bool expected : {false, true}) {
    send_event(KeyPress, 64);
    for (int i = 0; i < 4; ++i) {
      send_event(KeyPress, 52);
      send_event(KeyRelease, 52);
      if (g_engine.enabled() != expected) return 1;
    }
    send_event(KeyRelease, 64);
  }
  std::filesystem::remove(g_cfg_path);
  std::filesystem::remove(tmp);
  std::cout << "  [OK] X11 Ctrl+Shift+click and Alt+Z repeat\n";
}
