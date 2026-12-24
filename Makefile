.PHONY: release android all kernel drivers firmware busybox native java bootscr image docs tools update clean menuconfig help

all:
	@bash ./build.sh all

kernel:
	@bash ./build.sh kernel

drivers:
	@bash ./build.sh drivers

firmware:
	@bash ./build.sh firmware

busybox:
	@bash ./build.sh busybox

native:
	@bash ./build.sh native

java:
	@bash ./build.sh java

bootscr:
	@bash ./build.sh bootscr

image:
	@bash ./build.sh image

docs:
	@bash ./build.sh docs

tools:
	@bash ./build.sh tools

update:
	@bash ./build.sh update

release:
	@bash ./build.sh release

android:
	@bash ./build.sh android

menuconfig:
	@make -C kernel/linux-7.3.1 ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- menuconfig

clean:
	@bash ./build.sh clean

help:
	@echo "Bricked EV3 OS build:"
	@echo "  make all        - Build the whole system and the SD card image"
	@echo "  make kernel     - Build the Linux 7.3.1 kernel, device trees and uImage"
	@echo "  make drivers    - Report the LEGO driver status (the drivers are built with the kernel)"
	@echo "  make firmware   - Build the PRU firmware (ev3-pru1.fw) with TI PRU CGT"
	@echo "  make busybox    - Build BusyBox from source"
	@echo "  make native     - Build libev3core, ev3menu, ev3ctl, libev3native, ev3netd and the native services"
	@echo "  make java       - Build the Java API (bricked.jar) and the samples"
	@echo "  make bootscr    - Build the U-Boot boot script boot.scr"
	@echo "  make image      - Build the SD card image (512 MiB by default; needs root)"
	@echo "  make update     - Build the update file for a brick (after make all)"
	@echo "  make docs       - Build the guides and API references into output/docs"
	@echo "  make tools      - Build the ev3 command and the VS Code and IntelliJ IDEA extensions into output/tools"
	@echo "  make android    - Build the Android app into output/tools"
	@echo "  make release    - Prepare the release files in output/release (without Java)"
	@echo "  make menuconfig - Open the Linux 7.3.1 kernel configuration menu"
	@echo "  make clean      - Remove temporary build directories"
	@echo "  make help       - Show this help"
