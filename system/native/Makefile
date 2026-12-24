# Native C Daemons & Boot Tools Makefile for EV3 (Linux 7.3.1)
CROSS_COMPILE ?= arm-linux-gnueabi-
ifeq ($(origin CC),default)
CC = $(CROSS_COMPILE)gcc
endif
CFLAGS ?= -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O2 -Wall -Wextra -std=gnu99 -Isrc -Iinclude -I../libev3core/include
LDFLAGS := -s -L../libev3core/build -Wl,-rpath=/usr/lib:/lib

BIN = ../../build/bin
BUILD = build

COMMON = $(BUILD)/lcd.o
LIBEV3CORE_STATIC = ../libev3core/build/libev3core.a

# libstdc++ inside: PID 1 does not have to load 2 MB from the SD card
STATIC_CXX = -Wl,--gc-sections -static-libgcc -lpthread -lm -Wl,-Bstatic -lstdc++ -Wl,-Bdynamic

DAEMONS = $(BIN)/ev3_init $(BIN)/shutdown $(BIN)/jrun $(BIN)/ev3growfs

all: $(DAEMONS)

$(BUILD):
	mkdir -p $(BUILD) $(BIN)

$(BUILD)/%.o: src/%.c Makefile | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

# Completely static: it starts even when an update of the C library was interrupted
$(BIN)/ev3_init:  $(BUILD)/ev3_init.o    $(BUILD)/update.o $(COMMON) $(LIBEV3CORE_STATIC)
	$(CC) -s -static -Wl,--gc-sections -o $@ $^ -lstdc++ -lpthread -lm

$(BIN)/shutdown:  $(BUILD)/ev3shutdown.o $(COMMON) $(LIBEV3CORE_STATIC)
	$(CC) $(LDFLAGS) -o $@ $^ $(STATIC_CXX)

$(BIN)/jrun:      $(BUILD)/ev3jrun.o
	$(CC) $(LDFLAGS) -o $@ $^

$(BIN)/ev3growfs: $(BUILD)/ev3growfs.o
	$(CC) $(LDFLAGS) -o $@ $^

clean:
	rm -rf $(BUILD)

.PHONY: all clean

-include $(wildcard $(BUILD)/*.d)
