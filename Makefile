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

$(X11_BIN): platform/linux/keypod_x11.cpp $(CORE_SRCS) core/include/keypod_core.hpp core/src/viet_tables.hpp | $(BUILD_DIR)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Icore/include -Icore/src -o $@ platform/linux/keypod_x11.cpp $(CORE_SRCS) -lX11 -lXtst -lpthread

$(TEST_BIN): tests/test_engine.cpp $(CORE_SRCS) | $(BUILD_DIR)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Icore/include -o $@ tests/test_engine.cpp $(CORE_SRCS)

test: $(CORE_LIB) $(TEST_BIN)
	./$(TEST_BIN)
	python3 -c "import sys; from pathlib import Path; sys.path.insert(0, 'platform/linux'); from keypod_core_ffi import CoreEngine; e = CoreEngine(Path('/tmp/keypod_ffi_test_none.ini')); [e.process_char(c) for c in 'Vieetj']; w = e.current_word(); assert w == 'Việt', f'got {w}'; print('  [OK] Python FFI -> libkeypod_core.so:', w)"

install-linux: $(CORE_LIB)
	bash scripts/install-linux.sh

uninstall-linux:
	bash scripts/uninstall-linux.sh

clean:
	rm -rf $(BUILD_DIR)
