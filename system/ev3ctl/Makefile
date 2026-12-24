CROSS_COMPILE ?= arm-linux-gnueabi-
CXX ?= $(CROSS_COMPILE)g++
ROOT_DIR ?= $(CURDIR)/../..
LIBEV3CORE_DIR ?= $(ROOT_DIR)/system/libev3core
BUILD_BIN_DIR ?= $(ROOT_DIR)/build/bin
BUILD_LIB_DIR ?= $(ROOT_DIR)/build/lib

CXXFLAGS ?= -std=c++20 -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O2 -Wall -Wextra
CXXFLAGS += -I$(LIBEV3CORE_DIR)/include

LDFLAGS ?= -s -L$(BUILD_LIB_DIR) -L$(LIBEV3CORE_DIR)/build -lev3core -lpthread

TARGET := $(BUILD_BIN_DIR)/ev3ctl

all: $(TARGET)

$(TARGET): main.cpp Makefile | $(BUILD_BIN_DIR) build
	$(CXX) $(CXXFLAGS) -MMD -MP -MF build/ev3ctl.d -MT $@ $< $(LDFLAGS) -o $@

build:
	mkdir -p $@

$(BUILD_BIN_DIR):
	mkdir -p $(BUILD_BIN_DIR)

clean:
	rm -rf $(TARGET) build

.PHONY: all clean

-include $(wildcard build/*.d)
