# ev3link uses libev3core.so, build that first
ifeq ($(origin CXX),default)
CXX := arm-linux-gnueabi-g++
endif
ROOT_DIR ?= $(abspath ../..)
CORE := $(ROOT_DIR)/system/libev3core
LIBS ?= $(ROOT_DIR)/build/lib
BUILD ?= build

CXXFLAGS ?= -Os -march=armv5te -mtune=arm926ej-s
CXXFLAGS += -std=c++20 -Wall -Wextra -Wshadow -ffunction-sections -MMD -MP -I$(CORE)/include
LDFLAGS += -Wl,--gc-sections,--as-needed -s -L$(LIBS)

$(BUILD)/ev3link: main.cpp Makefile
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $< $(LDFLAGS) -lev3core -lpthread -lutil -o $@

clean:
	rm -rf $(BUILD)

.PHONY: clean
-include $(BUILD)/ev3link.d
