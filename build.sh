#!/usr/bin/env bash
#
# BRICKED - EV3 OS build pipeline
#
# Builds a complete EV3 OS image from source:
#   1. Linux kernel (7.3.1) + device tree -> uImage + modules
#   2. BusyBox userspace
#   3. Native services (ev3_init, shutdown, jrun)
#   4. libev3native shared library
#   5. ev3ctl CLI tool
#   6. U-Boot boot.scr
#   7. EXT4 rootfs + FAT boot partition on an SD card image
#
# Usage: ./build.sh [all|kernel|drivers|busybox|native|bootscr|image|clean]
#
set -euo pipefail

[[ "${DEBUG:-0}" == "1" ]] && set -x

# ---------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------

readonly ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
readonly KERNEL_SRC="$ROOT_DIR/kernel/linux-7.3.1"
readonly DRIVERS_SRC="$ROOT_DIR/drivers/lego-linux-drivers"
readonly FIRMWARE_SRC="$ROOT_DIR/firmware/pru-firmware"
readonly BUSYBOX_SRC="$ROOT_DIR/busybox"
readonly SYSTEM_DIR="$ROOT_DIR/system"
readonly OVERLAY_DIR="$ROOT_DIR/rootfs_overlay"

readonly BUILD_DIR="$ROOT_DIR/build"
readonly OUTPUT_DIR="${OUTPUT_DIR:-$ROOT_DIR/output}"
readonly STAGING_ROOTFS="$BUILD_DIR/rootfs_staging"
readonly MODULES_DIR="$BUILD_DIR/modules"
export KBUILD_BUILD_USER=bricked KBUILD_BUILD_HOST=ev3   # not the names of this computer
readonly BIN_DIR="$BUILD_DIR/bin"
readonly LIB_DIR="$BUILD_DIR/lib"
readonly STAMP_DIR="$BUILD_DIR/.stamps"
readonly FORCE="${FORCE:-0}"
# 0: without the Java runtime, whose license does not allow to give it to others
readonly JAVA_RUNTIME="${JAVA_RUNTIME:-1}"

readonly ARCH="arm"

# Auto-detect ARM cross-compiler if not overridden
if [[ -z "${CROSS_COMPILE:-}" ]]; then
    if command -v arm-linux-gnueabi-gcc >/dev/null 2>&1; then
        CROSS_COMPILE="arm-linux-gnueabi-"
    elif command -v arm-buildroot-linux-gnueabi-gcc >/dev/null 2>&1; then
        CROSS_COMPILE="arm-buildroot-linux-gnueabi-"
    elif command -v arm-linux-gcc >/dev/null 2>&1; then
        CROSS_COMPILE="arm-linux-"
    else
        CROSS_COMPILE="arm-linux-gnueabi-"
    fi
fi
readonly CROSS_COMPILE
readonly CC="${CROSS_COMPILE}gcc"
readonly CXX="${CROSS_COMPILE}g++"
readonly DTB_NAME="da850-lego-ev3.dtb"

# NOTE: partition labels are kept as EV3BOOT/EV3ROOT on purpose.
# The U-Boot boot script and possibly the EV3 boot ROM look them up by
# name; rename only if you also update boot.cmd accordingly.
readonly IMG_NAME="bricked-ev3-os.img"
readonly BOOT_FS_LABEL="EV3BOOT"
readonly ROOT_FS_LABEL="EV3ROOT"
readonly IMG_SIZE_MB="${IMG_SIZE_MB:-512}"
readonly BOOT_SIZE_MB="${BOOT_SIZE_MB:-32}"

readonly MAKE_JOBS="${MAKE_JOBS:-$(nproc)}"

# Auto-detect toolchain lib dir from GCC or fallback
_DETECTED_LIB_DIR="$(dirname "$("$CC" -print-file-name=libc.so 2>/dev/null || echo "")" 2>/dev/null || true)"
if [[ -z "$_DETECTED_LIB_DIR" || ! -d "$_DETECTED_LIB_DIR" || "$_DETECTED_LIB_DIR" == "." ]]; then
    _DETECTED_LIB_DIR="/usr/arm-linux-gnueabi/lib"
fi
readonly TOOLCHAIN_LIB_DIR="${TOOLCHAIN_LIB_DIR:-$_DETECTED_LIB_DIR}"

LOOPDEV=""
MOUNT_P1=""
MOUNT_P2=""

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------

# Colours only when stdout is a terminal, so piped/redirected output stays clean.
if [[ -t 1 ]]; then
    _c_reset=$'\033[0m'
    _c_info=$'\033[1;34m'
    _c_warn=$'\033[1;33m'
    _c_err=$'\033[1;31m'
else
    _c_reset=""; _c_info=""; _c_warn=""; _c_err=""
fi

log()  { printf '%s%s%s\n' "$_c_info" "$*" "$_c_reset" >&2; }
warn() { printf '%sWARN: %s%s\n' "$_c_warn" "$*" "$_c_reset" >&2; }
die()  { printf '%sERROR: %s%s\n' "$_c_err" "$*" "$_c_reset" >&2; exit 1; }
step() { log "==> $*"; }

# Incremental build stamp helpers (set FORCE=1 to bypass)
needs_rebuild() {
    local stamp_name="$1"
    local output_path="$2"
    shift 2
    local stamp="$STAMP_DIR/${stamp_name}.stamp"
    [[ "$FORCE" == "1" ]] && return 0
    [[ -e "$output_path" && -f "$stamp" ]] || return 0
    local p changed
    for p in "$@"; do
        [[ -e "$p" ]] || continue
        changed="$(find "$p" \
            \( -name .git -o -name build -o -name gen -o -name .tmp_versions \) -prune -o \
            -type f ! -name '*.o' ! -name '*.ko' ! -name '*.mod*' ! -name '.*.cmd' ! -name '*.d' ! -name 'modules.*' \
            -newer "$stamp" -print -quit 2>/dev/null || true)"
        [[ -n "$changed" ]] && return 0
    done
    return 1
}

mark_built() {
    mkdir -p "$STAMP_DIR"
    touch "$STAMP_DIR/${1}.stamp"
}

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

require_cmd() {
    local cmd="$1"
    command -v "$cmd" >/dev/null 2>&1 || die "missing required command: $cmd"
}

require_root() {
    [[ $EUID -eq 0 ]] || die "this operation requires root (loop device setup)"
}

reset_dir() {
    local dir="$1"
    if [[ -d "$dir" ]]; then
        find "$dir" -mindepth 1 -maxdepth 1 -exec rm -rf {} +
    else
        mkdir -p "$dir"
    fi
}

install_exec() {
    install -D -m 0755 "$1" "$2"
}

# "sudo make" would leave root-owned files behind and break later builds
# without sudo. Staging keeps root ownership, it is the source of the image.
restore_ownership() {
    [[ $EUID -eq 0 && -n "${SUDO_UID:-}" && "$SUDO_UID" != 0 ]] || return 0
    find "$ROOT_DIR" -xdev -path "$STAGING_ROOTFS" -prune -o \
        -user root -exec chown -h "$SUDO_UID:${SUDO_GID:-$SUDO_UID}" {} +
}

cleanup() {
    set +e
    local m busy=0
    for m in "$MOUNT_P1" "$MOUNT_P2"; do
        [[ -n "$m" ]] || continue
        if mountpoint -q "$m" && ! umount "$m"; then
            warn "cannot unmount $m, leaving it and $LOOPDEV in place"
            busy=1
            continue
        fi
        # rmdir, never rm -rf: it cannot delete the image contents.
        [[ ! -d "$m" ]] || rmdir "$m"
    done
    if [[ -n "$LOOPDEV" && $busy -eq 0 ]]; then
        kpartx -dv "$LOOPDEV" 2>/dev/null
        losetup -a | grep -q "${LOOPDEV}:" && losetup -d "$LOOPDEV"
    fi
    restore_ownership
    return 0
}
# Signals must exit explicitly, otherwise bash resumes the build after the
# handler. The exit then runs cleanup through the EXIT trap.
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# ---------------------------------------------------------------------------
# Host tools
# ---------------------------------------------------------------------------

check_tools() {
    step "checking host tools"
    local t
    for t in "$CC" "$CXX" mkimage parted mkfs.vfat mkfs.ext4 losetup kpartx \
             make cmake curl readelf unzip lzop; do
        require_cmd "$t"
    done
    log "toolchain OK ($("$CC" -dumpversion))"
}

# ---------------------------------------------------------------------------
# Kernel
# ---------------------------------------------------------------------------

build_kernel() {
    step "building Linux kernel 7.3.1"
    [[ -d "$KERNEL_SRC" ]]         || die "kernel source not found: $KERNEL_SRC"
    [[ -f "$KERNEL_SRC/.config" ]] || die ".config missing in $KERNEL_SRC"

    if ! needs_rebuild "kernel" "$BUILD_DIR/uImage" \
            "$KERNEL_SRC/.config" \
            "$KERNEL_SRC/firmware/ev3-pru1.fw" \
            "$KERNEL_SRC/arch/arm/boot/dts/ti/davinci" \
            "$KERNEL_SRC/drivers" \
            "$DRIVERS_SRC" \
            "$KERNEL_SRC/kernel" \
            "$KERNEL_SRC/mm" \
            "$KERNEL_SRC/fs" \
            "$KERNEL_SRC/net" \
            "$KERNEL_SRC/include" \
            "$KERNEL_SRC/sound" \
            "$KERNEL_SRC/crypto" \
            "$KERNEL_SRC/lib" \
            "$KERNEL_SRC/init"; then
        log "kernel up-to-date (skipping, use FORCE=1 to rebuild)"
        return 0
    fi

    (
        cd "$KERNEL_SRC"
        log "compiling zImage, dtbs and modules (-j$MAKE_JOBS)"
        make -j"$MAKE_JOBS" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
             zImage dtbs modules
        log "installing kernel modules to $MODULES_DIR"
        reset_dir "$MODULES_DIR"   # drop modules of previous kernel releases
        make -j"$MAKE_JOBS" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
             INSTALL_MOD_PATH="$MODULES_DIR" modules_install
    )

    local dtb="$KERNEL_SRC/arch/arm/boot/dts/ti/davinci/$DTB_NAME"
    [[ -f "$dtb" ]] || die "device tree blob not found: $dtb"

    local zd="$KERNEL_SRC/zImage.dtb"
    cat "$KERNEL_SRC/arch/arm/boot/zImage" "$dtb" > "$zd"

    mkimage -A arm -O linux -T kernel -C none \
            -a 0xc0008000 -e 0xc0008000 \
            -n "Linux-7.3.1-BRICKED" \
            -d "$zd" "$BUILD_DIR/uImage"

    log "uImage ready: $BUILD_DIR/uImage ($(stat -c %s "$BUILD_DIR/uImage") B)"
    mark_built "kernel"
}

# ---------------------------------------------------------------------------
# LEGO drivers and firmware
# ---------------------------------------------------------------------------

build_drivers() {
    step "LEGO drivers"
    [[ -d "$DRIVERS_SRC" ]] || { warn "$DRIVERS_SRC not present, skipping"; return 0; }
    log "sensors, motors and I2C live in the kernel tree - nothing to build"
}

build_firmware() {
    step "building / preparing PRU firmware"
    mkdir -p "$OVERLAY_DIR/lib/firmware"
    if ! needs_rebuild "firmware" "$KERNEL_SRC/firmware/ev3-pru1.fw" \
            "$FIRMWARE_SRC/ev3-pru1" \
            "$DRIVERS_SRC/ev3/firmware/ev3-pru1.fw"; then
        log "PRU firmware up-to-date (skipping, use FORCE=1 to rebuild)"
        return 0
    fi
    local fw_built=0
    if [[ -d "$FIRMWARE_SRC/ev3-pru1" ]]; then
        log "checking PRU firmware sources in $FIRMWARE_SRC/ev3-pru1"
        if command -v clpru >/dev/null 2>&1; then
            log "building ev3-pru1 firmware directly from source with clpru..."
            make -C "$FIRMWARE_SRC" PRU_CGT="${PRU_CGT:-/usr/share/ti/cgt-pru}"
            if [[ -f "$FIRMWARE_SRC/ev3-pru1/gen/ev3-pru1.fw" ]]; then
                install -D -m 0644 "$FIRMWARE_SRC/ev3-pru1/gen/ev3-pru1.fw" "$OVERLAY_DIR/lib/firmware/ev3-pru1.fw"
                install -D -m 0644 "$FIRMWARE_SRC/ev3-pru1/gen/ev3-pru1.fw" "$KERNEL_SRC/firmware/ev3-pru1.fw"
                log "installed freshly built ev3-pru1.fw to overlay and kernel firmware"
                fw_built=1
            fi
        else
            log "clpru not found; using repository prebuilt ev3-pru1.fw"
        fi
    fi
    if [[ $fw_built -eq 0 && -f "$DRIVERS_SRC/ev3/firmware/ev3-pru1.fw" ]]; then
        install -D -m 0644 "$DRIVERS_SRC/ev3/firmware/ev3-pru1.fw" "$OVERLAY_DIR/lib/firmware/ev3-pru1.fw"
        install -D -m 0644 "$DRIVERS_SRC/ev3/firmware/ev3-pru1.fw" "$KERNEL_SRC/firmware/ev3-pru1.fw"
    fi
    log "firmware setup completed"
    mark_built "firmware"
}

# ---------------------------------------------------------------------------
# BusyBox
# ---------------------------------------------------------------------------

build_busybox() {
    step "building BusyBox"
    [[ -d "$BUSYBOX_SRC" ]] || die "busybox source not found: $BUSYBOX_SRC"
    mkdir -p "$STAGING_ROOTFS"

    (
        cd "$BUSYBOX_SRC"
        if [[ ! -f .config ]]; then
            log "generating default defconfig"
            make ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" defconfig
        fi
        # A parallel "install" on a pristine tree fails: autoconf.h is not generated
        # yet. Generate it first, then build, then install.
        make ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" silentoldconfig </dev/null
        log "compiling (-j$MAKE_JOBS)"
        make -j"$MAKE_JOBS" ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" busybox
        make ARCH="$ARCH" CROSS_COMPILE="$CROSS_COMPILE" \
             CONFIG_PREFIX="$STAGING_ROOTFS" install
    )
}

# ---------------------------------------------------------------------------
# Native services, libev3native, ev3ctl
# ---------------------------------------------------------------------------

build_native() {
    step "building native services"
    mkdir -p "$BIN_DIR" "$LIB_DIR"

    if [[ -f "$SYSTEM_DIR/libev3core/CMakeLists.txt" ]]; then
        log "compiling libev3core (C++20 & C-ABI hardware engine)"
        mkdir -p "$SYSTEM_DIR/libev3core/build"
        (
            cd "$SYSTEM_DIR/libev3core/build"
            cmake .. -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" >/dev/null
            make -j$(nproc)
            install -D -m 0755 libev3core.so "$LIB_DIR/libev3core.so"
            install -D -m 0644 libev3core.a "$LIB_DIR/libev3core.a"
        )
    fi

    if [[ -f "$SYSTEM_DIR/ev3-menu/CMakeLists.txt" ]]; then
        log "compiling ev3menu (Modern Native C++20 Menu)"
        mkdir -p "$SYSTEM_DIR/ev3-menu/build"
        (
            cd "$SYSTEM_DIR/ev3-menu/build"
            cmake -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" ..
            make -j"$(nproc)"
            install -D -m 0755 ev3menu "$BIN_DIR/ev3menu"
            install -D -m 0755 ev3menu "$OVERLAY_DIR/usr/bin/ev3menu"
        )
    fi

    rm -f "$BIN_DIR/ev3-bt" "$OVERLAY_DIR/usr/bin/ev3-bt"

    if [[ -f "$SYSTEM_DIR/ev3-uart-ld.c" ]]; then
        if [[ "$FORCE" == "1" || ! -x "$BIN_DIR/ev3-uart-ld" || "$SYSTEM_DIR/ev3-uart-ld.c" -nt "$BIN_DIR/ev3-uart-ld" ]]; then
            log "compiling ev3-uart-ld (UART Line Discipline Daemon)"
            "$CC" -O2 "$SYSTEM_DIR/ev3-uart-ld.c" -o "$BIN_DIR/ev3-uart-ld"
            install -D -m 0755 "$BIN_DIR/ev3-uart-ld" "$OVERLAY_DIR/usr/bin/ev3-uart-ld"
        fi
    fi

    if [[ -f "$SYSTEM_DIR/native/Makefile" ]]; then
        log "compiling native daemons"
        make -C "$SYSTEM_DIR/native" CC="$CC" all
    else
        warn "native Makefile not found, skipping"
    fi

    if [[ -f "$SYSTEM_DIR/libev3native/Makefile" ]]; then
        log "compiling libev3native.so"
        if [[ "$FORCE" == "1" ]]; then
            make -C "$SYSTEM_DIR/libev3native" clean
        fi
        make -C "$SYSTEM_DIR/libev3native" CC="$CC" CXX="$CXX" all
        install -D -m 0755 \
            "$SYSTEM_DIR/libev3native/build/libev3native.so" \
            "$LIB_DIR/libev3native.so"
    else
        warn "libev3native Makefile not found, skipping"
    fi

    if [[ -f "$SYSTEM_DIR/ev3ctl/Makefile" ]]; then
        log "compiling ev3ctl CLI utility"
        make -C "$SYSTEM_DIR/ev3ctl" CXX="$CXX" all
        install -D -m 0755 "$BIN_DIR/ev3ctl" "$STAGING_ROOTFS/usr/bin/ev3ctl"
    fi

    if [[ -f "$ROOT_DIR/scripts/build_bt_minimal.sh" ]]; then
        if needs_rebuild "bt_minimal" "$OVERLAY_DIR/usr/libexec/bluetooth/bluetoothd" "$ROOT_DIR/scripts/build_bt_minimal.sh"; then
            log "ensuring minimal D-Bus + BlueZ (bluetoothd, bluetoothctl, btmgmt)"
            bash "$ROOT_DIR/scripts/build_bt_minimal.sh"
            mark_built "bt_minimal"
        else
            log "minimal D-Bus + BlueZ up-to-date (skipping)"
        fi
    fi

    # needs libdbus of the previous step
    log "compiling ev3netd (USB, Wi-Fi, Bluetooth and SSH service)"
    make -C "$SYSTEM_DIR/ev3netd" CXX="$CXX" ROOT_DIR="$ROOT_DIR"
    install -D -m 0755 "$SYSTEM_DIR/ev3netd/build/ev3netd" "$BIN_DIR/ev3netd"

    log "compiling ev3link (programs from a computer)"
    make -C "$SYSTEM_DIR/ev3link" CXX="$CXX" ROOT_DIR="$ROOT_DIR"
    install -D -m 0755 "$SYSTEM_DIR/ev3link/build/ev3link" "$BIN_DIR/ev3link"

    log "native build complete"
}

# ---------------------------------------------------------------------------
# Java API and samples
# ---------------------------------------------------------------------------

build_java() {
    step "building the Java API and samples"
    if ! needs_rebuild "java" "$BUILD_DIR/java/bricked.jar" \
            "$SYSTEM_DIR/ev3classes/src" "$SYSTEM_DIR/java_samples/src" "$SYSTEM_DIR/build_java.sh" \
            "$SYSTEM_DIR/libev3core/bindings/generate.py" "$SYSTEM_DIR/libev3core/include/ev3/c_api.h"; then
        log "Java up-to-date (skipping, use FORCE=1 to rebuild)"
        return 0
    fi
    require_cmd javac
    require_cmd jar
    bash "$SYSTEM_DIR/build_java.sh" "$BUILD_DIR/java"
    log "bricked.jar ready ($(stat -c %s "$BUILD_DIR/java/bricked.jar") B)"
    mark_built "java"
}

# ---------------------------------------------------------------------------
# U-Boot boot.scr
# ---------------------------------------------------------------------------

build_bootscr() {
    step "building U-Boot boot.scr"
    local cmd="$ROOT_DIR/boot.cmd"
    [[ -f "$cmd" ]] || { warn "boot.cmd not found, skipping"; return 0; }
    if ! needs_rebuild "bootscr" "$BUILD_DIR/boot.scr" "$cmd"; then
        log "boot.scr up-to-date (skipping)"
        return 0
    fi
    mkimage -C none -A arm -T script -d "$cmd" "$BUILD_DIR/boot.scr"
    log "boot.scr ready: $BUILD_DIR/boot.scr"
    mark_built "bootscr"
}

# ---------------------------------------------------------------------------
# Staging rootfs
# ---------------------------------------------------------------------------

populate_rootfs() {
    step "assembling root filesystem"

    reset_dir "$STAGING_ROOTFS"
    install -d -m 0755 \
        "$STAGING_ROOTFS"/{bin,sbin,usr/bin,usr/sbin,usr/lib,lib} \
        "$STAGING_ROOTFS"/{etc,proc,sys,dev,tmp,root,var/run,var/log} \
        "$STAGING_ROOTFS"/{home/root,media/bootfs} \
        "$STAGING_ROOTFS"/home/root/bricked/programs   # empty, so not in git
    chmod 1777 "$STAGING_ROOTFS/tmp"

    # BusyBox provides the base userspace.
    build_busybox

    # glibc runtime from the cross toolchain sysroot.
    [[ -d "$TOOLCHAIN_LIB_DIR" ]] || die "toolchain sysroot not found: $TOOLCHAIN_LIB_DIR"
    log "copying glibc runtime from $TOOLCHAIN_LIB_DIR"

    local pat f
    shopt -s nullglob
    for pat in 'ld-linux*.so*' 'libc.so*' 'libm.so*' 'libresolv.so*' \
               'libpthread.so*' 'libdl.so*' 'librt.so*' \
               'libnss_*.so*' 'libgcc_s.so*'; do
        for f in "$TOOLCHAIN_LIB_DIR"/$pat; do
            cp -a "$f" "$STAGING_ROOTFS/lib/"
        done
    done
    for f in "$TOOLCHAIN_LIB_DIR"/libstdc++.so*; do
        cp -a "$f" "$STAGING_ROOTFS/usr/lib/"
    done
    shopt -u nullglob

    # Kernel modules: only those matching the kernel in uImage
    local krel
    krel="$(cat "$KERNEL_SRC/include/config/kernel.release")"
    [[ -d "$MODULES_DIR/lib/modules/$krel" ]] \
        || die "modules for kernel $krel not found, run: FORCE=1 $0 kernel"
    log "installing kernel modules ($krel)"
    install -d "$STAGING_ROOTFS/lib/modules"
    cp -a "$MODULES_DIR/lib/modules/$krel" "$STAGING_ROOTFS/lib/modules/"
    rm -f "$STAGING_ROOTFS/lib/modules/$krel/"{build,source}   # links to the source on this computer

    # Overlay: MUST be applied BEFORE installing freshly compiled binaries and libraries!
    # Otherwise stale prebuilt ELFs in rootfs_overlay overwrite newly built artifacts.
    if [[ -d "$OVERLAY_DIR" ]]; then
        log "applying rootfs overlay (base files and configs)"
        cp -a "$OVERLAY_DIR/." "$STAGING_ROOTFS/"
        chmod 600 "$STAGING_ROOTFS/etc/shadow"   # git does not keep it
    fi
    if [[ "$JAVA_RUNTIME" == 0 ]]; then
        rm -rf "$STAGING_ROOTFS"/home/root/bricked/{jre,ejre*}
    fi
    if [[ ! -x "$STAGING_ROOTFS/home/root/bricked/jre/bin/java" ]]; then
        rm -f "$STAGING_ROOTFS/home/root/bricked/jre"
        log "the system will be without Java, install it on the brick with: ev3 java"
    fi
    install -D -m 0644 "$ROOT_DIR/scripts/java-classes.txt" "$STAGING_ROOTFS/usr/lib/ev3/java-classes.txt"

    # PID 1
    [[ -f "$BIN_DIR/ev3_init" ]] || die "ev3_init was not built"
    rm -f "$STAGING_ROOTFS/sbin/init"
    install_exec "$BIN_DIR/ev3_init" "$STAGING_ROOTFS/sbin/init"
    log "installed PID 1: /sbin/init"

    # Remaining native binaries
    local f
    for f in "$BIN_DIR"/*; do
        [[ -f "$f" ]] || continue
        install_exec "$f" "$STAGING_ROOTFS/usr/bin/$(basename "$f")"
        if [[ -d "$STAGING_ROOTFS/home/root/bricked/bin" ]]; then
            install_exec "$f" "$STAGING_ROOTFS/home/root/bricked/bin/$(basename "$f")"
        fi
    done

    # libev3native
    if [[ -f "$LIB_DIR/libev3native.so" ]]; then
        install -D -m 0755 "$LIB_DIR/libev3native.so" \
            "$STAGING_ROOTFS/usr/lib/libev3native.so"
        install -D -m 0755 "$LIB_DIR/libev3native.so" \
            "$STAGING_ROOTFS/home/root/bricked/lib/libev3native.so"
    fi

    # libev3core (C++20 & C-ABI hardware engine)
    if [[ -f "$LIB_DIR/libev3core.so" ]]; then
        rm -f "$STAGING_ROOTFS/lib/libev3core.so" # an old copy there would be used first
        install -D -m 0755 "$LIB_DIR/libev3core.so" \
            "$STAGING_ROOTFS/usr/lib/libev3core.so"
        install -D -m 0644 "$LIB_DIR/libev3core.a" \
            "$STAGING_ROOTFS/usr/lib/libev3core.a"
        install -d "$STAGING_ROOTFS/usr/include/ev3"
        cp -a "$SYSTEM_DIR/libev3core/include/ev3/." "$STAGING_ROOTFS/usr/include/ev3/"
    fi

    log "installing the Java API"
    install -d "$STAGING_ROOTFS"/home/root/bricked/{lib,samples}
    install -m 0644 "$BUILD_DIR"/java/*.jar "$STAGING_ROOTFS/home/root/bricked/lib/"
    rm -rf "$STAGING_ROOTFS/home/root/bricked/samples"
    install -d "$STAGING_ROOTFS"/home/root/bricked/samples/{original,python}
    install -m 0644 "$BUILD_DIR"/java/samples/*.jar "$STAGING_ROOTFS/home/root/bricked/samples/"
    install -m 0644 "$BUILD_DIR"/java/samples/original/*.jar "$STAGING_ROOTFS/home/root/bricked/samples/original/"
    install -m 0644 "$SYSTEM_DIR"/python_samples/*.py "$STAGING_ROOTFS/home/root/bricked/samples/python/"

    log "installing Python and MicroPython"
    bash "$ROOT_DIR/scripts/install_python.sh" "$STAGING_ROOTFS"
    log "installing SSH and Wi-Fi firmware"
    bash "$ROOT_DIR/scripts/install_network.sh" "$STAGING_ROOTFS"
    ln -sfn ev3netd "$STAGING_ROOTFS/usr/bin/ev3net"

    # Ensure libstdc++ is in /lib so early init can always resolve it
    if [[ -f "$STAGING_ROOTFS/usr/lib/libstdc++.so.6" ]]; then
        cp -a "$STAGING_ROOTFS"/usr/lib/libstdc++.so* "$STAGING_ROOTFS/lib/"
    fi

    log "installing the debuggers"
    bash "$ROOT_DIR/scripts/install_debug.sh" "$STAGING_ROOTFS"

    # needs the final jars and libraries
    if [[ ! -e "$STAGING_ROOTFS/home/root/bricked/jre" ]]; then
        :
    elif command -v qemu-arm >/dev/null 2>&1; then
        log "building the archive of Java classes"
        bash "$ROOT_DIR/scripts/build_java_cache.sh" "$STAGING_ROOTFS"
    else
        warn "qemu-arm not found (package qemu-user): Java programs will start 3 times slower"
    fi
    chmod -R go-w "$STAGING_ROOTFS/home/root/bricked"

    # Configure runtime library path
    install -d "$STAGING_ROOTFS/etc"
    cat > "$STAGING_ROOTFS/etc/ld.so.conf" <<'EOF'
/lib
/usr/lib
/home/root/bricked/lib
EOF

    # Overlay files belong to the build user, on the brick they must be root's.
    if [[ $EUID -eq 0 ]]; then
        chown -hR 0:0 "$STAGING_ROOTFS"
    fi

    # Device nodes. ev3_init recreates these at boot; here we create them
    # so the image is self-consistent when mounted elsewhere. mknod will
    # silently fail without root - that's fine.
    install -d "$STAGING_ROOTFS/dev/input"
    mknod -m 0620 "$STAGING_ROOTFS/dev/input/event0" c 13 64 2>/dev/null || true
    mknod -m 0600 "$STAGING_ROOTFS/dev/fb0"          c 29  0 2>/dev/null || true

    python3 "$ROOT_DIR/scripts/build_update.py" manifest "$STAGING_ROOTFS" "$(cat "$ROOT_DIR/VERSION")"

    if [[ -x "$ROOT_DIR/scripts/check_rootfs_libs.sh" ]]; then
        log "verifying rootfs shared library integrity"
        "$ROOT_DIR/scripts/check_rootfs_libs.sh" "$STAGING_ROOTFS"
    fi
}

# ---------------------------------------------------------------------------
# SD card image
# ---------------------------------------------------------------------------

build_image() {
    require_root
    step "building SD card image"

    local img="$OUTPUT_DIR/$IMG_NAME"
    mkdir -p "$OUTPUT_DIR"

    log "creating ${IMG_SIZE_MB} MiB raw image"
    dd if=/dev/zero of="$img" bs=1M count="$IMG_SIZE_MB" status=progress

    log "partitioning (${BOOT_SIZE_MB} MiB FAT32 boot + ext4 root)"
    parted --script "$img" \
        mklabel msdos \
        mkpart primary fat32 1MiB "$((1 + BOOT_SIZE_MB))MiB" \
        mkpart primary ext4  "$((1 + BOOT_SIZE_MB))MiB" 100% \
        set 1 boot on

    LOOPDEV="$(losetup -f --show "$img")"
    log "loop device: $LOOPDEV"
    kpartx -av "$LOOPDEV"
    local pfx="/dev/mapper/$(basename "$LOOPDEV")"
    local part1="${pfx}p1"
    local part2="${pfx}p2"
    sleep 1

    mkfs.vfat -F 32 -n "$BOOT_FS_LABEL" "$part1" >/dev/null
    # all tables are written here, so the brick does not do it in the background
    mkfs.ext4 -F -E lazy_itable_init=0,lazy_journal_init=0 -L "$ROOT_FS_LABEL" "$part2" >/dev/null

    MOUNT_P1="$(mktemp -d /tmp/bricked_boot.XXXXXX)"
    MOUNT_P2="$(mktemp -d /tmp/bricked_root.XXXXXX)"
    mount "$part1" "$MOUNT_P1"
    mount "$part2" "$MOUNT_P2"

    log "copying rootfs into the ext4 partition"
    cp -a "$STAGING_ROOTFS/." "$MOUNT_P2/"

    log "populating the FAT boot partition"
    install -m 0644 "$BUILD_DIR/uImage" "$MOUNT_P1/uImage"
    [[ -f "$BUILD_DIR/boot.scr" ]] \
        && install -m 0644 "$BUILD_DIR/boot.scr" "$MOUNT_P1/boot.scr"

    if [[ -f "$ROOT_DIR/system/bootconfig/EV3BOOT.INI" ]]; then
        install -m 0644 "$ROOT_DIR/system/bootconfig/EV3BOOT.INI" "$MOUNT_P1/EV3BOOT.INI"
    fi

    sync
    log "image ready: $img ($(du -h "$img" | cut -f1))"
}

# The same system as a file that the tool ev3 installs without the SD card
build_update() {
    step "building the update file"
    [[ -f "$STAGING_ROOTFS/usr/lib/ev3/manifest" ]] || die "no rootfs, run first: $0 all"
    mkdir -p "$OUTPUT_DIR"
    rm -f "$OUTPUT_DIR"/bricked-*.ev3update
    python3 "$ROOT_DIR/scripts/build_update.py" pack "$STAGING_ROOTFS" "$BUILD_DIR/uImage" "$BUILD_DIR/boot.scr" \
        "$OUTPUT_DIR/bricked-$(cat "$ROOT_DIR/VERSION").ev3update"
}

# The app for phones. Gradle keeps its files in the home folder, so it runs as the user behind sudo.
build_android() {
    local out="$1" user="${SUDO_USER:-}" home="$HOME" sdk version
    version="$(cat "$ROOT_DIR/VERSION")"
    if [[ -n "$user" ]]; then home="$(getent passwd "$user" | cut -d: -f6)"; fi
    sdk="${ANDROID_HOME:-$home/android-sdk}"
    [[ -d "$sdk/platforms" ]] || { log "no Android SDK in $sdk, the app is not built (see docs/13-android.md)"; return 1; }
    step "building the app for Android"
    [[ -n "${EV3_ANDROID_KEY:-}" ]] || log "EV3_ANDROID_KEY is not set, the app gets the test key of this computer"
    local run=(env "HOME=$home" "ANDROID_HOME=$sdk")
    if [[ $EUID -eq 0 && -n "$user" ]]; then run=(sudo --preserve-env=EV3_ANDROID_KEY,EV3_ANDROID_PASSWORD,EV3_ANDROID_ALIAS -u "$user" "${run[@]}"); fi
    ( cd "$ROOT_DIR/tools/android" && "${run[@]}" ./gradlew --console=plain -q assembleRelease ) || { log "the app was not built"; return 1; }
    mkdir -p "$out"
    rm -f "$out"/ev3-bricked-*.apk
    cp "$ROOT_DIR/tools/android/app/build/outputs/apk/release/app-release.apk" "$out/ev3-bricked-$version.apk"
    log "app ready: $out/ev3-bricked-$version.apk"
}

# Everything for a release on GitHub in output/release
build_release() {
    require_root
    local out="$ROOT_DIR/output/release" version
    version="$(cat "$ROOT_DIR/VERSION")"
    rm -rf "$out"
    env JAVA_RUNTIME=0 OUTPUT_DIR="$out" bash "$ROOT_DIR/build.sh" all
    if [[ -n "$(find "$STAGING_ROOTFS" -name rt.jar -print -quit)" ]]; then
        die "there is a Java runtime in the release"
    fi
    step "packing the release $version"
    bash "$ROOT_DIR/tools/build.sh" "$out"
    [[ -f "$out/ev3-intellij.zip" ]] || die "the plugin for IntelliJ IDEA was not built"
    if [[ "${SKIP_ANDROID:-0}" == "1" ]]; then
        log "Android app is built by the release workflow's Android job"
    else
        build_android "$out" || log "the release is without the app"
    fi
    ( cd "$out"
      mv ev3-vscode.vsix "ev3-bricked-$version.vsix"
      mv ev3-intellij.zip "ev3-bricked-intellij-$version.zip"
      cp "$ROOT_DIR/LICENSE" "$ROOT_DIR/THIRD_PARTY.md" .
      python3 - "$version" <<'PY'
import os, sys, zipfile
version = sys.argv[1]
for name, files in {f"bricked-{version}.img.zip": [f for f in os.listdir() if f.endswith(".img")] + ["LICENSE", "THIRD_PARTY.md"],
                    f"ev3-tool-{version}.zip": ["ev3.pyz", "ev3.cmd", "ev3", "install.py", "LICENSE", "THIRD_PARTY.md"]}.items():
    with zipfile.ZipFile(name, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for f in files:
            z.write(f)
PY
      rm -f ./*.img ev3.pyz ev3.cmd ev3 install.py LICENSE THIRD_PARTY.md
      sha256sum ./*.* > SHA256SUMS )
    log "release ready: $out"
    ls -lh "$out"
}

# ---------------------------------------------------------------------------
# Clean
# ---------------------------------------------------------------------------

clean_all() {
    step "cleaning build artifacts"
    rm -rf "${BUILD_DIR:?}"/* "${OUTPUT_DIR:?}"/*
    [[ -d "$KERNEL_SRC" ]]  && ( cd "$KERNEL_SRC"  && make ARCH="$ARCH" clean || true )
    [[ -d "$BUSYBOX_SRC" ]] && ( cd "$BUSYBOX_SRC" && make ARCH="$ARCH" clean || true )
    log "done"
}

# ---------------------------------------------------------------------------
# Dispatcher
# ---------------------------------------------------------------------------

usage() {
    cat <<EOF
Usage: $(basename "$0") COMMAND

Commands:
  all       build everything (kernel, firmware, native, bootscr, rootfs, image)
  kernel    build Linux kernel + modules
  drivers   report LEGO driver status (no-op)
  firmware  prepare and install PRU firmware
  busybox   install BusyBox into staging rootfs
  native    build native services, libev3native and ev3ctl
  java      build the Java API (bricked.jar) and samples
  bootscr   build U-Boot boot.scr
  image     build SD card image (requires root; runs kernel/firmware/native/bootscr)
  update    file for updating a brick without the SD card (after all, as root)
  release   files for a release on GitHub in output/release, without Java (as root)
  tools     command ev3 and extensions for VS Code and IntelliJ IDEA in output/tools
  android   app for Android phones in output/tools
  docs      reference and guides for all languages in output/docs
  clean     remove build artifacts

Environment:
  MAKE_JOBS      parallel jobs (default: nproc)
  IMG_SIZE_MB    image size in MiB (default: 512)
  BOOT_SIZE_MB   FAT boot partition size in MiB (default: 32)
  DEBUG=1        enable set -x
EOF
}

main() {
    local cmd="${1:-all}"
    case "$cmd" in
        all)
            check_tools
            build_firmware
            build_kernel
            build_native
            build_java
            build_bootscr
            populate_rootfs   # invokes build_busybox
            build_image
            build_update
            log "BRICKED image built"
            ;;
        kernel)   check_tools; build_kernel ;;
        drivers)  build_drivers ;;
        firmware) check_tools; build_firmware ;;
        busybox)  check_tools; build_busybox ;;
        native)   check_tools; build_native ;;
        java)     build_java ;;
        bootscr)  check_tools; build_bootscr ;;
        image)
            check_tools
            build_firmware
            build_kernel
            build_native
            build_java
            build_bootscr
            populate_rootfs
            build_image
            ;;
        docs)   python3 "$ROOT_DIR/scripts/build_docs.py" "$OUTPUT_DIR/docs" ;;
        android) build_android "$OUTPUT_DIR/tools" ;;
        update) build_update ;;
        release) build_release ;;
        tools)
            if [[ ! -f "$LIB_DIR/libev3core.so" || ! -f "$BUILD_DIR/java/bricked.jar" ]]; then
                build_native
                build_java
            fi
            bash "$ROOT_DIR/tools/build.sh" "$OUTPUT_DIR/tools"
            ;;
        clean)  clean_all ;;
        -h|--help|help) usage ;;
        *) usage; exit 1 ;;
    esac
}

main "$@"