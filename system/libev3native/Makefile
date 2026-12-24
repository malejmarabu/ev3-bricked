# Makefile for libev3native.so linking against libev3core
CROSS_COMPILE ?= arm-linux-gnueabi-
CC ?= $(CROSS_COMPILE)gcc
CXX ?= $(CROSS_COMPILE)g++

# Auto-detect JAVA_HOME and JNI include paths if not provided
ifeq ($(JAVA_HOME),)
    JAVA_HOME := $(shell readlink -f /usr/bin/javac 2>/dev/null | sed 's:/bin/javac::' || echo "/usr/lib/jvm/default-java")
endif

JNI_INCLUDES := -I$(JAVA_HOME)/include -I$(JAVA_HOME)/include/linux
ifeq ($(wildcard $(JAVA_HOME)/include/jni.h),)
    # Fallback to known Linux paths if JAVA_HOME does not contain jni.h
    JNI_INCLUDES := $(shell find /usr/lib/jvm -name "jni.h" -printf "-I%h -I%h/linux\n" 2>/dev/null | head -n 1)
endif

# Relative paths to sister directories inside the repository
ROOT_DIR ?= $(CURDIR)/../..
LIBEV3CORE_DIR ?= $(ROOT_DIR)/system/libev3core
BUILD_LIB_DIR ?= $(ROOT_DIR)/build/lib

CFLAGS ?= -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -fPIC -O2 -Wall -Wextra -std=gnu99
CFLAGS += $(JNI_INCLUDES) -I$(LIBEV3CORE_DIR)/include

LDFLAGS ?= -shared -lpthread -L$(BUILD_LIB_DIR) -L$(LIBEV3CORE_DIR)/build -lev3core -s

BUILD := build
TARGET := $(BUILD)/libev3native.so

SRCS := src/jni.c

OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS)) $(BUILD)/ev3_java.o
BINDINGS := $(LIBEV3CORE_DIR)/bindings/generate.py
C_API := $(LIBEV3CORE_DIR)/include/ev3/c_api.h

all: $(TARGET)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# the functions of libev3core for dev.bricked.internal.io.Core
$(BUILD)/ev3_java.c: $(BINDINGS) $(C_API) | $(BUILD)
	python3 $(BINDINGS) $(C_API) $(BUILD)

$(BUILD)/ev3_java.o: $(BUILD)/ev3_java.c Makefile
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(TARGET): $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean

-include $(wildcard $(BUILD)/*.d)
