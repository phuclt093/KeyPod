CXX ?= g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -fPIC -Icore/include
BUILD_DIR := build

CORE_SRCS := core/src/engine.cpp core/src/config.cpp core/src/c_api.cpp
CORE_LIB := $(BUILD_DIR)/libkeypod_core.so
X11_BIN := $(BUILD_DIR)/keypod-x11
TEST_BIN := $(BUILD_DIR)/test_engine

.PHONY: all test deb clean install-linux uninstall-linux

all: $(CORE_LIB) $(X11_BIN)

deb: all
	bash packaging/linux/build-deb.sh

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(CORE_LIB): $(CORE_SRCS) core/include/keypod_core.hpp core/include/keypod_api.h core/src/viet_tables.hpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -shared -o $@ $(CORE_SRCS)

$(X11_BIN): platform/linux/keypod_x11.cpp platform/linux/x11_timing.hpp platform/linux/x11_pending.hpp $(CORE_SRCS) core/include/keypod_core.hpp core/src/viet_tables.hpp | $(BUILD_DIR)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Icore/include -Icore/src -o $@ platform/linux/keypod_x11.cpp $(CORE_SRCS) -lX11 -lXtst -lpthread

$(TEST_BIN): tests/test_engine.cpp platform/linux/x11_timing.hpp platform/linux/x11_pending.hpp $(CORE_SRCS) | $(BUILD_DIR)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Icore/include -o $@ tests/test_engine.cpp $(CORE_SRCS)

ifeq ($(shell uname -s),Linux)
$(BUILD_DIR)/test_x11_race: tests/test_x11_race.cpp platform/linux/keypod_x11.cpp platform/linux/x11_timing.hpp platform/linux/x11_pending.hpp $(CORE_LIB)
	$(CXX) $(CXXFLAGS) -Icore/src -o $@ $< -L$(BUILD_DIR) -lkeypod_core -lX11 -lXtst -lpthread -Wl,-rpath,'$$ORIGIN'

.PHONY: test-x11
test-x11: $(BUILD_DIR)/test_x11_race
	KEYPOD_X11_TIMING=fast $<
	KEYPOD_X11_TIMING=compat $<

test: test-x11
endif

test: $(CORE_LIB) $(TEST_BIN)
	./$(TEST_BIN)
	python3 -c "import sys; from pathlib import Path; sys.path.insert(0, 'platform/linux'); from keypod_core_ffi import CoreEngine; e = CoreEngine(Path('/tmp/keypod_ffi_test_none.ini')); [e.process_char(c) for c in 'Vieetj']; w = e.current_word(); assert w == 'Việt', f'got {w}'; print('  [OK] Python FFI -> libkeypod_core.so:', w)"
	python3 -c "import sys; sys.path.insert(0, 'platform/linux'); import keypod_updater as u; assert u.compare_versions('1.0.5', '1.0.4') == 1; assert u.compare_versions('v1.0.5', '1.0.5') == 0; assert u.compare_versions('1.0.4', '1.0.5') == -1; a = u.select_linux_deb_asset([{'name':'KeyPod-Setup-1.0.5.exe','browser_download_url':'https://x/a.exe','size':1},{'name':'keypod_1.0.5_amd64.deb','browser_download_url':'https://x/a.deb','size':2}], arch='amd64'); assert a and a['name'] == 'keypod_1.0.5_amd64.deb'; orig = u._fetch_json; u._fetch_json = lambda url, ua, acc, to: (_ for _ in ()).throw(RuntimeError('403')) if 'api.github.com' in url else {'version':'1.0.5','html_url':'https://keypod.pages.dev','assets':[{'name':'keypod_1.0.5_amd64.deb','browser_download_url':'https://x/b.deb'}]}; res = u.fetch_latest_release(current_version='1.0.4', arch='amd64'); u._fetch_json = orig; assert res['update_available'] and res['latest_version'] == '1.0.5' and res['asset']['name'] == 'keypod_1.0.5_amd64.deb'; print('  [OK] KeyPod Linux updater SemVer, asset selection & update.json fallback')"

install-linux: $(CORE_LIB)
	bash scripts/install-linux.sh

uninstall-linux:
	bash scripts/uninstall-linux.sh

clean:
	rm -rf $(BUILD_DIR)
