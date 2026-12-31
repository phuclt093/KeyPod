// KeyPod cho macOS — Native Objective-C++ (CGEventTap + NSStatusBar + LaunchAgent Auto-start)
// Giấy phép: MIT License
#import <Cocoa/Cocoa.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>

#include <string>
#include <unordered_map>
#include "keypod_core.hpp"

static constexpr int64_t KEYPOD_EVENT_TAG = 0x4B504F44;
static keypod::Engine g_engine;
static std::unordered_map<std::string, bool> g_app_modes;
static CFMachPortRef g_event_tap = nullptr;
static bool g_ctrl_shift_armed = false;

@interface KeyPodDelegate : NSObject <NSApplicationDelegate>
@property (strong) NSStatusItem* statusItem;
- (void)refreshMenu;
- (void)toggleEnabled;
@end

static KeyPodDelegate* g_delegate = nil;

static NSString* launchAgentPath() {
  return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/LaunchAgents/vn.keypod.app.plist"];
}

static bool isAutoStartEnabled() {
  return [[NSFileManager defaultManager] fileExistsAtPath:launchAgentPath()];
}

static bool setAutoStartEnabled(bool enable) {
  NSString* plistPath = launchAgentPath();
  NSFileManager* fm = [NSFileManager defaultManager];
  if (!enable) {
    if ([fm fileExistsAtPath:plistPath]) {
      return [fm removeItemAtPath:plistPath error:nil];
    }
    return true;
  }
  NSString* dir = [plistPath stringByDeletingLastPathComponent];
  [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
  NSString* exePath = [[NSBundle mainBundle] executablePath];
  if (!exePath) exePath = [[[NSProcessInfo processInfo] arguments] firstObject];

  NSDictionary* plist = @{
    @"Label": @"vn.keypod.app",
    @"ProgramArguments": @[exePath],
    @"RunAtLoad": @YES,
    @"KeepAlive": @NO,
    @"ProcessType": @"Interactive",
  };
  return [plist writeToFile:plistPath atomically:YES];
}

static void sendKeyResult(const keypod::KeyResult& res) {
  CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
  if (!src) return;
  CGEventSourceSetUserData(src, KEYPOD_EVENT_TAG);

  for (int i = 0; i < res.backspace_count; ++i) {
    CGEventRef down = CGEventCreateKeyboardEvent(src, kVK_Delete, true);
    CGEventRef up = CGEventCreateKeyboardEvent(src, kVK_Delete, false);
    CGEventSetIntegerValueField(down, kCGEventSourceUserData, KEYPOD_EVENT_TAG);
    CGEventSetIntegerValueField(up, kCGEventSourceUserData, KEYPOD_EVENT_TAG);
    CGEventPost(kCGHIDEventTap, down);
    CGEventPost(kCGHIDEventTap, up);
    CFRelease(down);
    CFRelease(up);
  }

  if (!res.text.empty()) {
    NSString* ns = [NSString stringWithUTF8String:res.text.c_str()];
    NSUInteger len = [ns length];
    if (len > 0) {
      std::vector<UniChar> u16(len);
      [ns getCharacters:u16.data() range:NSMakeRange(0, len)];
      // Gửi từng đoạn nhỏ (tối đa 20 UniChar/event theo giới hạn CGEvent)
      for (NSUInteger offset = 0; offset < len; offset += 20) {
        NSUInteger chunk = std::min<NSUInteger>(20, len - offset);
        CGEventRef down = CGEventCreateKeyboardEvent(src, 0, true);
        CGEventRef up = CGEventCreateKeyboardEvent(src, 0, false);
        CGEventKeyboardSetUnicodeString(down, chunk, u16.data() + offset);
        CGEventKeyboardSetUnicodeString(up, chunk, u16.data() + offset);
        CGEventSetIntegerValueField(down, kCGEventSourceUserData, KEYPOD_EVENT_TAG);
        CGEventSetIntegerValueField(up, kCGEventSourceUserData, KEYPOD_EVENT_TAG);
        CGEventPost(kCGHIDEventTap, down);
        CGEventPost(kCGHIDEventTap, up);
        CFRelease(down);
        CFRelease(up);
      }
    }
  }
  CFRelease(src);
}

static CGEventRef eventTapCallback(CGEventTapProxy, CGEventType type, CGEventRef event, void*) {
  if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
    if (g_event_tap) CGEventTapEnable(g_event_tap, true);
    return event;
  }
  if (CGEventGetIntegerValueField(event, kCGEventSourceUserData) == KEYPOD_EVENT_TAG) {
    return event;
  }

  CGEventFlags flags = CGEventGetFlags(event);
  bool ctrl = (flags & kCGEventFlagMaskControl) != 0;
  bool shift = (flags & kCGEventFlagMaskShift) != 0;
  bool opt = (flags & kCGEventFlagMaskAlternate) != 0;
  bool cmd = (flags & kCGEventFlagMaskCommand) != 0;

  if (type == kCGEventLeftMouseDown || type == kCGEventRightMouseDown ||
      type == kCGEventOtherMouseDown) {
    g_ctrl_shift_armed = false;
    g_engine.reset();
    return event;
  }

  if (type == kCGEventFlagsChanged) {
    if (ctrl && shift && !opt && !cmd) {
      g_ctrl_shift_armed = true;
    } else if (g_ctrl_shift_armed && !ctrl && !shift) {
      g_ctrl_shift_armed = false;
      dispatch_async(dispatch_get_main_queue(), ^{ [g_delegate toggleEnabled]; });
    } else if (opt || cmd) {
      g_ctrl_shift_armed = false;
    }
    return event;
  }

  if (type != kCGEventKeyDown) return event;
  g_ctrl_shift_armed = false;

  CGKeyCode keycode = static_cast<CGKeyCode>(CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode));

  // Option+Z đổi nhanh V/E
  if (opt && !ctrl && !cmd && keycode == kVK_ANSI_Z) {
    if (CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat)) return nullptr;
    dispatch_async(dispatch_get_main_queue(), ^{ [g_delegate toggleEnabled]; });
    return nullptr;
  }

  if (ctrl || opt || cmd) {
    g_engine.reset();
    return event;
  }

  if (!g_engine.enabled()) return event;

  if (keycode == kVK_Delete) {
    auto res = g_engine.process_backspace();
    if (res.handled) {
      sendKeyResult(res);
      return nullptr;
    }
    return event;
  }

  if (keycode == kVK_Escape) {
    auto res = g_engine.restore_raw();
    if (res.handled) {
      sendKeyResult(res);
      return nullptr;
    }
    g_engine.reset();
    return event;
  }

  if (keycode == kVK_Return || keycode == kVK_ANSI_KeypadEnter || keycode == kVK_Tab ||
      keycode == kVK_LeftArrow || keycode == kVK_RightArrow ||
      keycode == kVK_UpArrow || keycode == kVK_DownArrow ||
      keycode == kVK_Home || keycode == kVK_End) {
    auto res = g_engine.process_word_break(0);
    if (res.handled) sendKeyResult(res);
    return event;
  }

  UniChar chars[4]{};
  UniCharCount actual = 0;
  CGEventKeyboardGetUnicodeString(event, 4, &actual, chars);
  if (actual == 1 && chars[0] >= 0x20 && chars[0] <= 0x7E) {
    auto res = g_engine.process_char(static_cast<char>(chars[0]));
    if (res.handled) {
      sendKeyResult(res);
      return nullptr;
    }
  }
  return event;
}

@implementation KeyPodDelegate

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
  g_delegate = self;
  auto cfg = keypod::load_config();
  g_engine.set_config(cfg);
  if (cfg.auto_start && !isAutoStartEnabled()) {
    setAutoStartEnabled(true);
  }
  keypod::save_config(cfg);

  self.statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
  [self refreshMenu];

  // Nhớ chế độ V/E theo từng ứng dụng đang kích hoạt
  [[[NSWorkspace sharedWorkspace] notificationCenter]
      addObserver:self
         selector:@selector(activeAppChanged:)
             name:NSWorkspaceDidActivateApplicationNotification
           object:nil];

  // Kiểm tra quyền Accessibility (Trợ năng)
  NSDictionary* opts = @{(__bridge id)kAXTrustedCheckOptionPrompt: @YES};
  if (!AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts)) {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"KeyPod cần quyền Trợ năng (Accessibility)";
    alert.informativeText = @"Mở System Settings → Privacy & Security → Accessibility và bật KeyPod, sau đó mở lại KeyPod.";
    [alert addButtonWithTitle:@"Đã hiểu"];
    [alert runModal];
  }

  CGEventMask mask = CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventFlagsChanged) |
                     CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventRightMouseDown) |
                     CGEventMaskBit(kCGEventOtherMouseDown);
  g_event_tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap,
                                 kCGEventTapOptionDefault, mask, eventTapCallback, nullptr);
  if (g_event_tap) {
    CFRunLoopSourceRef src = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, g_event_tap, 0);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), src, kCFRunLoopCommonModes);
    CGEventTapEnable(g_event_tap, true);
    CFRelease(src);
  }

  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(12 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
    [self checkForUpdatesInteractive:NO];
  });
}

- (void)activeAppChanged:(NSNotification*)note {
  g_engine.reset();
  if (!g_engine.config().per_app_mode) return;
  NSRunningApplication* app = note.userInfo[NSWorkspaceApplicationKey];
  if (!app.bundleIdentifier) return;
  std::string bid = [app.bundleIdentifier UTF8String];
  auto it = g_app_modes.find(bid);
  if (it != g_app_modes.end() && it->second != g_engine.enabled()) {
    g_engine.set_enabled(it->second);
    [self refreshMenu];
  }
}

- (void)toggleEnabled {
  g_engine.toggle_enabled();
  if (g_engine.config().per_app_mode) {
    NSRunningApplication* app = [[NSWorkspace sharedWorkspace] frontmostApplication];
    if (app.bundleIdentifier) {
      g_app_modes[[app.bundleIdentifier UTF8String]] = g_engine.enabled();
    }
  }
  keypod::save_config(g_engine.config());
  [self refreshMenu];
}

- (void)setTelex { auto c = g_engine.config(); c.method = keypod::InputMethod::Telex; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)setVni { auto c = g_engine.config(); c.method = keypod::InputMethod::VNI; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)setUnicode { auto c = g_engine.config(); c.charset = keypod::Charset::Unicode; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)setTcvn3 { auto c = g_engine.config(); c.charset = keypod::Charset::TCVN3; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)setVniWin { auto c = g_engine.config(); c.charset = keypod::Charset::VNIWindows; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)toggleModern { auto c = g_engine.config(); c.modern_tone = !c.modern_tone; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)toggleRestore { auto c = g_engine.config(); c.auto_restore_english = !c.auto_restore_english; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)togglePerApp { auto c = g_engine.config(); c.per_app_mode = !c.per_app_mode; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)toggleMacro { auto c = g_engine.config(); c.macro_enabled = !c.macro_enabled; g_engine.set_config(c); keypod::save_config(c); [self refreshMenu]; }
- (void)toggleAutoStart {
  bool next = !isAutoStartEnabled();
  setAutoStartEnabled(next);
  auto c = g_engine.config(); c.auto_start = next; g_engine.set_config(c); keypod::save_config(c);
  [self refreshMenu];
}
static NSString* currentAppVersion() {
  NSString* v = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
  return (v && [v length] > 0) ? v : @"1.0.18";
}

static NSComparisonResult compareVersions(NSString* a, NSString* b) {
  NSString* ca = [a stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
  NSString* cb = [b stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
  if ([ca hasPrefix:@"v"] || [ca hasPrefix:@"V"]) ca = [ca substringFromIndex:1];
  if ([cb hasPrefix:@"v"] || [cb hasPrefix:@"V"]) cb = [cb substringFromIndex:1];
  return [ca compare:cb options:NSNumericSearch];
}

- (void)handleUpdatePayload:(NSData*)data interactive:(BOOL)interactive {
  NSDictionary* json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  NSString* tag = [json isKindOfClass:[NSDictionary class]] ? (json[@"tag_name"] ?: json[@"version"]) : nil;
  if (![tag isKindOfClass:[NSString class]] || [tag length] == 0) return;

  NSString* cur = currentAppVersion();
  NSString* latest = ([tag hasPrefix:@"v"] || [tag hasPrefix:@"V"]) ? [tag substringFromIndex:1] : tag;
  BOOL hasUpdate = (compareVersions(latest, cur) == NSOrderedDescending);
  NSString* releaseUrl = [json[@"html_url"] isKindOfClass:[NSString class]] ? json[@"html_url"] : @"https://keypod.pages.dev/download.html";

  NSString* dmgUrl = nil;
  NSString* dmgName = nil;
  NSArray* assets = [json[@"assets"] isKindOfClass:[NSArray class]] ? json[@"assets"] : @[];
  for (NSDictionary* a in assets) {
    NSString* name = a[@"name"];
    NSString* dl = a[@"browser_download_url"];
    if ([name isKindOfClass:[NSString class]] && [dl isKindOfClass:[NSString class]] &&
        [[name lowercaseString] hasSuffix:@".dmg"]) {
      dmgName = name;
      dmgUrl = dl;
      break;
    }
  }

  dispatch_async(dispatch_get_main_queue(), ^{
    if (!hasUpdate) {
      if (interactive) {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.messageText = [NSString stringWithFormat:@"KeyPod đã là phiên bản mới nhất (v%@)", cur];
        alert.informativeText = @"Chưa có bản phát hành nào mới hơn.";
        [alert addButtonWithTitle:@"Đóng"];
        [alert runModal];
      }
      return;
    }

    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = [NSString stringWithFormat:@"Đã có bản KeyPod v%@!", latest];
    alert.informativeText = [NSString stringWithFormat:@"Phiên bản hiện tại: v%@\nBấm \"Tải & Mở bộ cài\" để tải gói .dmg và kéo vào Applications.", cur];
    [alert addButtonWithTitle:@"Tải & Mở bộ cài"];
    [alert addButtonWithTitle:@"Để sau"];
    if ([alert runModal] != NSAlertFirstButtonReturn) return;

    if (!dmgUrl) {
      [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:releaseUrl]];
      return;
    }
    NSURL* dlUrl = [NSURL URLWithString:dmgUrl];
    [[[NSURLSession sharedSession] downloadTaskWithURL:dlUrl completionHandler:^(NSURL* loc, NSURLResponse* r2, NSError* e2) {
      if (e2 || !loc) {
        dispatch_async(dispatch_get_main_queue(), ^{
          [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:releaseUrl]];
        });
        return;
      }
      NSString* dlDir = [NSHomeDirectory() stringByAppendingPathComponent:@"Downloads"];
      NSString* dest = [dlDir stringByAppendingPathComponent:(dmgName ?: @"KeyPod-update.dmg")];
      NSFileManager* fm = [NSFileManager defaultManager];
      [fm removeItemAtPath:dest error:nil];
      if ([fm moveItemAtURL:loc toURL:[NSURL fileURLWithPath:dest] error:nil]) {
        dispatch_async(dispatch_get_main_queue(), ^{
          [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:dest]];
        });
      }
    }] resume];
  });
}

- (void)checkForUpdatesInteractive:(BOOL)interactive {
  NSURL* url = [NSURL URLWithString:@"https://api.github.com/repos/phuclt093/KeyPod/releases/latest"];
  NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:url];
  [req setValue:@"application/vnd.github+json" forHTTPHeaderField:@"Accept"];
  [req setValue:[NSString stringWithFormat:@"KeyPod/%@", currentAppVersion()] forHTTPHeaderField:@"User-Agent"];
  req.timeoutInterval = 12.0;

  [[[NSURLSession sharedSession] dataTaskWithRequest:req completionHandler:^(NSData* data, NSURLResponse* resp, NSError* err) {
    NSInteger code = [resp isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse*)resp).statusCode : 0;
    if (!err && data && code >= 200 && code < 300) {
      [self handleUpdatePayload:data interactive:interactive];
      return;
    }
    // Dự phòng sang https://keypod.pages.dev/update.json khi GitHub API bị rate-limit hoặc lỗi
    NSURL* fbUrl = [NSURL URLWithString:@"https://keypod.pages.dev/update.json"];
    NSMutableURLRequest* fbReq = [NSMutableURLRequest requestWithURL:fbUrl];
    [fbReq setValue:@"application/json" forHTTPHeaderField:@"Accept"];
    [fbReq setValue:[NSString stringWithFormat:@"KeyPod/%@", currentAppVersion()] forHTTPHeaderField:@"User-Agent"];
    fbReq.timeoutInterval = 12.0;
    [[[NSURLSession sharedSession] dataTaskWithRequest:fbReq completionHandler:^(NSData* fbData, NSURLResponse* fbResp, NSError* fbErr) {
      NSInteger fbCode = [fbResp isKindOfClass:[NSHTTPURLResponse class]] ? ((NSHTTPURLResponse*)fbResp).statusCode : 0;
      if (!fbErr && fbData && fbCode >= 200 && fbCode < 300) {
        [self handleUpdatePayload:fbData interactive:interactive];
        return;
      }
      if (interactive) {
        dispatch_async(dispatch_get_main_queue(), ^{
          NSAlert* alert = [[NSAlert alloc] init];
          alert.messageText = @"Không kiểm tra được cập nhật KeyPod";
          alert.informativeText = @"Không kết nối được tới máy chủ cập nhật. Bạn có thể mở trang tải để kiểm tra thủ công.";
          [alert addButtonWithTitle:@"Mở trang tải về"];
          [alert addButtonWithTitle:@"Đóng"];
          if ([alert runModal] == NSAlertFirstButtonReturn) {
            [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"https://keypod.pages.dev/download.html"]];
          }
        });
      }
    }] resume];
  }] resume];
}

- (void)checkForUpdates {
  [self checkForUpdatesInteractive:YES];
}

- (void)openConfig {
  keypod::save_config(g_engine.config());
  NSString* p = [NSString stringWithUTF8String:keypod::default_config_path().c_str()];
  [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:p]];
}
- (void)convertClipTcvn3 { [self convertClipboardFrom:keypod::Charset::TCVN3 to:keypod::Charset::Unicode]; }
- (void)convertClipVni { [self convertClipboardFrom:keypod::Charset::VNIWindows to:keypod::Charset::Unicode]; }
- (void)convertClipboardFrom:(keypod::Charset)src to:(keypod::Charset)dst {
  NSPasteboard* pb = [NSPasteboard generalPasteboard];
  NSString* s = [pb stringForType:NSPasteboardTypeString];
  if (!s) return;
  std::string out = keypod::Engine::convert_text([s UTF8String], src, dst);
  [pb clearContents];
  [pb setString:[NSString stringWithUTF8String:out.c_str()] forType:NSPasteboardTypeString];
}

- (void)refreshMenu {
  const auto& c = g_engine.config();
  self.statusItem.button.title = c.enabled ? @"V" : @"E";
  self.statusItem.button.toolTip = c.enabled ? @"KeyPod — Tiếng Việt" : @"KeyPod — Tiếng Anh";

  NSMenu* m = [[NSMenu alloc] init];
  auto addItem = [&](NSString* title, SEL act, bool checked) {
    NSMenuItem* it = [[NSMenuItem alloc] initWithTitle:title action:act keyEquivalent:@""];
    it.target = self;
    it.state = checked ? NSControlStateValueOn : NSControlStateValueOff;
    [m addItem:it];
  };

  addItem(@"Bật gõ Tiếng Việt (Ctrl+Shift / ⌥Z)", @selector(toggleEnabled), c.enabled);
  [m addItem:[NSMenuItem separatorItem]];
  addItem(@"Kiểu gõ: Telex", @selector(setTelex), c.method == keypod::InputMethod::Telex);
  addItem(@"Kiểu gõ: VNI", @selector(setVni), c.method == keypod::InputMethod::VNI);
  [m addItem:[NSMenuItem separatorItem]];
  addItem(@"Bảng mã: Unicode", @selector(setUnicode), c.charset == keypod::Charset::Unicode);
  addItem(@"Bảng mã: TCVN3 (ABC)", @selector(setTcvn3), c.charset == keypod::Charset::TCVN3);
  addItem(@"Bảng mã: VNI-Windows", @selector(setVniWin), c.charset == keypod::Charset::VNIWindows);
  [m addItem:[NSMenuItem separatorItem]];
  addItem(@"Đặt dấu kiểu mới (oà, uý)", @selector(toggleModern), c.modern_tone);
  addItem(@"Tự khôi phục từ tiếng Anh", @selector(toggleRestore), c.auto_restore_english);
  addItem(@"Nhớ V/E theo từng ứng dụng", @selector(togglePerApp), c.per_app_mode);
  addItem(@"Bật bảng gõ tắt (Macro)", @selector(toggleMacro), c.macro_enabled);
  [m addItem:[NSMenuItem separatorItem]];
  addItem(@"Chuyển Clipboard: TCVN3 → Unicode", @selector(convertClipTcvn3), false);
  addItem(@"Chuyển Clipboard: VNI-Windows → Unicode", @selector(convertClipVni), false);
  [m addItem:[NSMenuItem separatorItem]];
  addItem(@"Khởi động cùng macOS", @selector(toggleAutoStart), isAutoStartEnabled());
  addItem(@"Mở file cấu hình & bảng gõ tắt…", @selector(openConfig), false);
  addItem([NSString stringWithFormat:@"Kiểm tra cập nhật… (v%@)", currentAppVersion()], @selector(checkForUpdates), false);
  [m addItem:[NSMenuItem separatorItem]];
  NSMenuItem* quit = [[NSMenuItem alloc] initWithTitle:@"Thoát KeyPod" action:@selector(terminate:) keyEquivalent:@"q"];
  [m addItem:quit];

  self.statusItem.menu = m;
}

@end

int main(int argc, const char* argv[]) {
  @autoreleasepool {
    NSApplication* app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    KeyPodDelegate* delegate = [[KeyPodDelegate alloc] init];
    app.delegate = delegate;
    [app run];
  }
  return 0;
}
