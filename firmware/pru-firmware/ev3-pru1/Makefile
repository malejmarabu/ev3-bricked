# Makefile for LEGO MINDSTORMS EV3 PRU1 Firmware
# Builds ev3-pru1.fw for AM1808 PRU core using TI PRU CGT

PRU_CGT ?= /usr/share/ti/cgt-pru

ifeq ($(wildcard $(PRU_CGT)/bin/clpru),)
$(error PRU_CGT directory '$(PRU_CGT)' does not contain bin/clpru. Please set PRU_CGT.)
endif

CC = $(PRU_CGT)/bin/clpru
AR = $(PRU_CGT)/bin/arpru

GEN_DIR = gen
TARGET = $(GEN_DIR)/ev3-pru1.fw
MAP = $(GEN_DIR)/ev3-pru1.map

LINKER_CMD = AM18xx_PRU.cmd
RPMSG_LIB_DIR = ../pru-software-support-package/lib/src/rpmsg_lib
RPMSG_LIB = $(RPMSG_LIB_DIR)/gen/rpmsg_lib.lib

INCLUDES = --include_path=$(PRU_CGT)/include \
           --include_path=../include \
           --include_path=../pru-software-support-package/include

CFLAGS = -v1 -O2 -DAM18XX --display_error_number --endian=little --hardware_mac=off \
         --obj_directory=$(GEN_DIR) --pp_directory=$(GEN_DIR) -ppd -ppa

LFLAGS = -z -i$(PRU_CGT)/lib -i$(PRU_CGT)/include --reread_libs --warn_sections \
         --stack_size=0x100 --heap_size=0x100

SOURCES = main.c
OBJECTS = $(patsubst %.c,$(GEN_DIR)/%.obj,$(SOURCES))

all: $(RPMSG_LIB) $(TARGET)

$(RPMSG_LIB):
	@$(MAKE) -C $(RPMSG_LIB_DIR) PRU_CGT=$(PRU_CGT)

$(TARGET): $(OBJECTS) $(LINKER_CMD) $(RPMSG_LIB)
	@mkdir -p $(GEN_DIR)
	@echo "Linking $(TARGET)..."
	$(CC) $(CFLAGS) $(LFLAGS) -o $@ $(OBJECTS) -m$(MAP) $(LINKER_CMD) --library=$(RPMSG_LIB) --library=libc.a
	@echo "PRU firmware built: $@"

$(GEN_DIR)/%.obj: %.c
	@mkdir -p $(GEN_DIR)
	@echo "Compiling $<..."
	$(CC) $(INCLUDES) $(CFLAGS) -fe $@ $<

clean:
	@$(MAKE) -C $(RPMSG_LIB_DIR) clean PRU_CGT=$(PRU_CGT)
	rm -rf $(GEN_DIR) *.obj *.out *.map *.fw

.PHONY: all clean $(RPMSG_LIB)
