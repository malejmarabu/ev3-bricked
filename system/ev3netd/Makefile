# ev3netd links libdbus from the sysroot that scripts/build_bt_minimal.sh creates.
# make predefines CXX, so ?= would keep the compiler of the host
ifeq ($(origin CXX),default)
CXX := arm-linux-gnueabi-g++
endif
ROOT_DIR ?= $(abspath ../..)
SYSROOT ?= $(ROOT_DIR)/build/bt_sysroot/usr
BUILD ?= build

CXXFLAGS ?= -Os -march=armv5te -mtune=arm926ej-s
CXXFLAGS += -std=c++20 -Wall -Wextra -fno-rtti -ffunction-sections -MMD -MP \
	-I$(SYSROOT)/include/dbus-1.0 -I$(SYSROOT)/lib/dbus-1.0/include
LDFLAGS += -Wl,--gc-sections,--as-needed -s -L$(SYSROOT)/lib
OBJS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(wildcard src/*.cpp))

$(BUILD)/ev3netd: $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^ -ldbus-1

$(BUILD)/%.o: src/%.cpp Makefile
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD)

.PHONY: clean
-include $(OBJS:.o=.d)
