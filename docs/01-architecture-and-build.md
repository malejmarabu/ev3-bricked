# 01 — Bricked EV3 OS architecture and build pipeline

This document describes the overall architecture of **Bricked EV3 OS**, the layout of the source repository and the complete build pipeline driven by `Makefile` and `build.sh`.

---

## 1. Overall architecture of Bricked EV3 OS

**Bricked EV3 OS** is a lightweight Linux distribution for the programmable **LEGO MINDSTORMS EV3** brick, built entirely from source code. The system is designed with an emphasis on a low memory footprint, fast startup and direct access to peripherals without the overhead of heavy desktop or init systems (`systemd`).

### 1.1 Target hardware (LEGO MINDSTORMS EV3)

| Parameter | Specification |
| :--- | :--- |
| **SoC / CPU** | Texas Instruments **AM1808 / DA850**, **ARM926EJ-S** core (ARMv5TE, 300–456 MHz) |
| **ABI and compilation** | `arm-linux-gnueabi` (soft-float: `-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft`) |
| **Memory** | **64 MiB DDR2 RAM** (shared between the Linux kernel, the framebuffer, native services and the JVM, if present) |
| **Coprocessors** | 2× TI PRU (PRU0, PRU1) in the PRUSS subsystem — PRU1 runs the custom firmware `ev3-pru1.fw`, which reads the tacho-motor quadrature encoders, controls the LED PWM and regulates motor power 1000 times per second |
| **Display** | Monochrome **178 × 128 px** LCD, **Sitronix ST7586** controller on the SPI bus (DRM framebuffer `/dev/fb0`) |
| **Storage** | microSD card with two partitions: `EV3BOOT` (FAT32, 32 MiB) + `EV3ROOT` (ext4, the rest of the capacity) |

### 1.2 Software layers of the system

```
┌────────────────────────────────────────────────────────────────────────┐
│  User interface & applications                                         │
│   • C++20 ev3menu (/usr/bin/ev3menu) — primary menu, run by ev3_init   │
│   • CLI tool ev3ctl (/usr/bin/ev3ctl)                                  │
│   • Programs in C++, Python, MicroPython and Java (bricked.jar, jrun)  │
├────────────────────────────────────────────────────────────────────────┤
│  Libraries and system services                                         │
│   • libev3core (.so/.a) — C++20 & C-ABI hardware engine                │
│   • libev3native.so — JNI binding of Java to libev3core                │
│   • ev3_init (PID 1 /sbin/init), shutdown, ev3-uart-ld                 │
│   • ev3netd — USB, Wi-Fi, Bluetooth (BlueZ 5.79 + D-Bus), SSH          │
│   • ev3link — programs from a computer, VS Code and IntelliJ IDEA      │
├────────────────────────────────────────────────────────────────────────┤
│  Base userspace                                                        │
│   • BusyBox (basic UNIX utilities and shell)                           │
│   • glibc runtime from the cross-toolchain sysroot + libstdc++.so*     │
├────────────────────────────────────────────────────────────────────────┤
│  Linux kernel 7.3.1 (uImage = zImage + da850-lego-ev3.dtb)             │
│   • DRM driver st7586, LEGO motor/sensor/battery drivers in the kernel │
│   • PRU ev3-pru1.fw — encoders, LEDs, motor regulation (RPMsg/virtio)  │
├────────────────────────────────────────────────────────────────────────┤
│  Bootloader U-Boot (boot.scr <- boot.cmd)                              │
└────────────────────────────────────────────────────────────────────────┘
```

#### Key components

1. **Linux 7.3.1 (`kernel/linux-7.3.1/`)**
   - Compiled into `zImage`, to which the Device Tree Blob `da850-lego-ev3.dtb` is appended (`zImage.dtb`), and then wrapped with `mkimage` into the U-Boot image `uImage` (load address and entry point `0xc0008000`, name `Linux-7.3.1-BRICKED`).
   - The kernel contains integrated drivers for LEGO EV3 peripherals (motors, sensors, I2C, power/battery, ST7586 display) as well as support for modules installed in `/lib/modules/`.
2. **BusyBox + glibc**
   - BusyBox (`busybox/`) provides the basic POSIX/UNIX tools and the `sh` shell.
   - Dynamic linking is provided by `glibc` copied directly from the sysroot of the ARM cross-compiler used (`ld-linux*.so*`, `libc.so*`, `libm.so*`, `libpthread.so*`, `libdl.so*`, `librt.so*`, `libresolv.so*`, `libnss_*.so*`, `libgcc_s.so*`, `libstdc++.so*`).
   - The dynamic linker search paths are written in `/etc/ld.so.conf`: `/lib`, `/usr/lib`, `/home/root/bricked/lib`.
3. **Custom PID 1 (`ev3_init`) and boot configuration**
   - Instead of `sysvinit` or `systemd`, the native C binary `ev3_init` runs as `/sbin/init`.
   - It mounts the pseudo-filesystems (`/proc`, `/sys`, `/dev`, `/dev/pts`, `/dev/shm`) and the boot partition `/media/bootfs`, disconnects `vtconsole` to free `/dev/fb0`, reads `/media/bootfs/EV3BOOT.INI` (log level, `MENU`, `WATCHDOG`, `BOOTANI`, JVM settings) and runs the init scripts `/etc/init.d/S##*`.
4. **C++20 native menu (`ev3menu`) and the HAL (`libev3core`)**
   - `libev3core` (`system/libev3core/`) is a C++20 library (both shared and static) with a C-ABI layer for access to motors, sensors, ports, the display, sound, events and fonts.
   - `ev3menu` (`system/ev3-menu/`) is a native C++20 graphical menu running directly on the framebuffer. It is started directly by `ev3_init` as `/usr/bin/ev3menu`; the script `/home/root/bricked/bin/startmenu` only exists for older `EV3BOOT.INI` files that still name it as the `MENU` target.
5. **Java**
   - The Java runtime is not part of the repository. It is installed on the brick with `ev3 java`, which downloads OpenJDK 8 from Azul, see [chapter 11](./11-computer-and-ide.md).
   - The API is `bricked.jar`. It is built from `system/ev3classes/src`. Programs are launched by `jrun`.
   - Fast startup is provided by the class archive `classes.jsa`, see [chapter 06](./06-programming.md).

---

## 2. Repository layout

| Path | Purpose and contents |
| :--- | :--- |
| `Makefile` | User interface for the build (`make <target>`). It delegates the individual targets to `bash ./build.sh <target>`, except for `menuconfig` and `help`. |
| `build.sh` | Main orchestration script of the whole build pipeline (`set -euo pipefail`). It drives compilation, incremental stamps, rootfs assembly and SD image creation. |
| `boot.cmd` | Source text script for the U-Boot bootloader (`setenv verify`, `fatload`, `setenv bootargs`, `bootm`). |
| `kernel/` | Linux kernel sources in `kernel/linux-7.3.1/` (including `.config`, the DTS/DTB for `da850-lego-ev3` and the target `firmware/ev3-pru1.fw`). |
| `busybox/` | BusyBox sources for building the base userspace into `build/rootfs_staging`. |
| `firmware/` | PRU firmware sources in `firmware/pru-firmware/` (`ev3-pru1/main.c`, `AM18xx_PRU.cmd`, `pru-software-support-package/`). |
| `drivers/` | The `drivers/lego-linux-drivers/` directory with the source material of the LEGO drivers and a backup precompiled `ev3/firmware/ev3-pru1.fw`. The sensor, motor and I2C drivers themselves are integrated in `kernel/linux-7.3.1/`. |
| `tools/` | The `ev3` command written in Python (`ev3/`), the VS Code, IntelliJ IDEA and Android (`android/`) projects, `build.sh` for packing the tools into `output/tools/`, and their tests. |
| `system/` | All custom system and application software:<br>• `native/` — C daemons `ev3_init`, `shutdown`, `jrun`<br>• `libev3core/` — C++20/C-ABI hardware library<br>• `libev3native/` — JNI library `libev3native.so`<br>• `ev3-menu/` — native C++20 menu (`ev3menu`)<br>• `ev3ctl/` — C++20 CLI tool (`ev3ctl`)<br>• `ev3-uart-ld.c` — UART line discipline daemon<br>• `ev3netd/` — network service and command `ev3net`<br>• `ev3link/` — uploads, runs and watches programs from a computer<br>• `ev3classes/` — Java API sources<br>• `java_samples/` — Java sample programs<br>• `python_samples/` — Python sample programs<br>• `build_java.sh` — compiles the Java API and samples<br>• `bootconfig/EV3BOOT.INI` — production boot configuration |
| `rootfs_overlay/` | Static skeleton of the root filesystem (configuration `/etc/`, init scripts `/etc/init.d/`, `startmenu`, outputs of the BlueZ/D-Bus builds). |
| `scripts/` | Helper scripts for the build and validation:<br>• `check_rootfs_libs.sh` — checks the shared libraries of all ELF binaries in the staging rootfs<br>• `build_bt_minimal.sh` — downloads and cross-compiles the minimal D-Bus + BlueZ stack<br>• `install_python.sh` — Python, MicroPython and the `ev3core` module<br>• `install_network.sh` — SSH server and Wi-Fi adapter firmware<br>• `install_debug.sh` — debug libraries for Java and C++ (gdbserver)<br>• `build_java_cache.sh` — class archive for fast Java startup (needs `qemu-arm`)<br>• `build_docs.py` — builds the documentation web pages<br>• `build_update.py` — creates the system manifest and the `.ev3update` file<br>• `public_tree.sh` — creates clean public copies of the repository and the kernel<br>• `test_tools.sh` — builds and tests the API and tools for the computer<br>• `test_android.sh` — tests the Android app with the real ev3link and simulated motors<br>• `release_in_debian.sh` — builds the release files in an empty Debian<br>• `ci_error.sh` — writes the reason for a failed GitHub run to the summary |
| `build/` | Working directory created during the build (`uImage`, `boot.scr`, `java/`, `bin/`, `lib/`, `modules/`, `rootfs_staging/`, `.stamps/`, `dl/`, `bt_build/`, `bt_sysroot/`). |
| `output/` | Output directory containing the final SD card image `bricked-ev3-os.img`. |

---

## 3. Build pipeline in `Makefile` and `build.sh`

### 3.1 Environment configuration and toolchain detection

The `build.sh` script supports the following environment variables:

* `CROSS_COMPILE` — if not set, it is searched for automatically in this order: `arm-linux-gnueabi-`, `arm-buildroot-linux-gnueabi-`, `arm-linux-` (default fallback `arm-linux-gnueabi-`).
* `TOOLCHAIN_LIB_DIR` — detected via `"$CC" -print-file-name=libc.so` (fallback `/usr/arm-linux-gnueabi/lib`).
* `MAKE_JOBS` — number of parallel `make` jobs (default `$(nproc)`).
* `IMG_SIZE_MB` — total size of the SD card image in MiB (default `512`).
* `BOOT_SIZE_MB` — size of the FAT32 boot partition in MiB (default `32`).
* `PRU_CGT` — path to the TI PRU Code Generation Tools for `clpru` (default `/usr/share/ti/cgt-pru`).
* `FORCE=1` — forces recompilation regardless of incremental stamps.
* `DEBUG=1` — enables `set -x` for tracing commands in `build.sh`.

Before the compilation steps, the `check_tools` function verifies the presence of the tools on the host: `$CC`, `$CXX`, `mkimage`, `parted`, `mkfs.vfat`, `mkfs.ext4`, `losetup`, `kpartx`, `make`, `cmake`, `curl`, `readelf`, `unzip` and `lzop`. Building Java needs `javac` and `jar`.

### 3.2 Overview of all targets (`Makefile` & `build.sh`)

| Target | Function in `build.sh` / action | What exactly it does |
| :--- | :--- | :--- |
| `all` | `check_tools`, `build_firmware`, `build_kernel`, `build_native`, `build_java`, `build_bootscr`, `populate_rootfs`, `build_image`, `build_update` | Complete build of the whole OS from the firmware and kernel up to the 512 MiB image `output/bricked-ev3-os.img`. |
| `kernel` | `build_kernel` | Checks `kernel/linux-7.3.1/.config`, compiles `zImage`, `dtbs` and `modules`, installs the modules into `build/modules`, joins `zImage` + `da850-lego-ev3.dtb` into `zImage.dtb` and creates `build/uImage` via `mkimage` (`-a 0xc0008000 -e 0xc0008000`). |
| `drivers` | `build_drivers` | Informational no-op target: checks the presence of `drivers/lego-linux-drivers` and prints that the sensor, motor and I2C drivers are already directly in the kernel tree. |
| `firmware` | `build_firmware` | If the `clpru` compiler is available, compiles `firmware/pru-firmware/ev3-pru1` from the C sources (`gen/ev3-pru1.fw`). Otherwise it uses the precompiled `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw`. It copies the result to `rootfs_overlay/lib/firmware/ev3-pru1.fw` and to `kernel/linux-7.3.1/firmware/ev3-pru1.fw`. |
| `busybox` | `build_busybox` | If `.config` is missing in `busybox/`, generates `defconfig`. Then compiles BusyBox and installs it into `build/rootfs_staging` (`CONFIG_PREFIX`). |
| `native` | `build_native` | Builds:<br>1. `libev3core` (CMake -> `libev3core.so`, `libev3core.a`)<br>2. `ev3menu` (CMake -> `build/bin/ev3menu` and `rootfs_overlay/usr/bin/ev3menu`)<br>3. `ev3-uart-ld` (`$CC -O2`)<br>4. `system/native` (`ev3_init`, `shutdown`, `jrun`, `ev3growfs`)<br>5. `libev3native.so` (`system/libev3native`)<br>6. `ev3ctl` (`system/ev3ctl`)<br>7. Minimal D-Bus + BlueZ via `scripts/build_bt_minimal.sh` (`expat 2.6.4`, `zlib 1.3.1`, `libffi 3.4.6`, `glib 2.56.4`, `dbus 1.14.10`, `readline 8.2`, `bluez 5.79`)<br>8. `ev3netd` (`system/ev3netd`)<br>9. `ev3link` (`system/ev3link`) |
| `java` | `build_java` | Using `system/build_java.sh`, compiles `bricked.jar` and 15 samples into `build/java/`. |
| `bootscr` | `build_bootscr` | Compiles `boot.cmd` into the binary U-Boot script `build/boot.scr`. |
| `update` | `scripts/build_update.py` | Creates `output/bricked-<version>.ev3update` from the finished system for updating the brick without removing the card ([docs/11](11-computer-and-ide.md)). It is part of `all`. The version number is in the `VERSION` file. |
| `docs` | `scripts/build_docs.py` | Creates the documentation of all languages in `output/docs/`. Needs only Python and a JDK. It ends with an error when a public function has no description or a link leads nowhere. |
| `tools` | `tools/build.sh` | Builds the `ev3` command, the VS Code extension and (when IntelliJ IDEA and JDK 21 are available) the IntelliJ IDEA plugin into `output/tools/`. If `build/lib/libev3core.so` or `build/java/bricked.jar` is missing, it first runs `build_native` and `build_java`. |
| `android` | `build_android` | Uses Gradle in `tools/android` to build the app for Android phones and copies the APK to `output/tools/ev3-bricked-<version>.apk`. It needs the Android SDK in `$ANDROID_HOME` or `~/android-sdk` and fails without it. |
| `release` | `build_release` | Requires `root`. Builds the whole system without a Java runtime into `output/release/` (`JAVA_RUNTIME=0`), then runs `tools/build.sh`; builds the Android app if the SDK is available, renames the files, adds `LICENSE` and `THIRD_PARTY.md`, creates `bricked-<version>.img.zip` and `ev3-tool-<version>.zip`, and writes `SHA256SUMS`. |
| `image` | `build_image` (+ previous steps) | Requires `root` privileges (`require_root`). Runs the same steps as `all` except for the update file (thanks to stamps, unchanged parts are skipped), assembles `rootfs_staging` and generates `output/bricked-ev3-os.img`. |
| `clean` | `clean_all` | Deletes the contents of `build/*` and `output/*` and runs `make ARCH=arm clean` in `kernel/linux-7.3.1` and `busybox`. |
| `menuconfig` | *(only in `Makefile`)* | Runs `make -C kernel/linux-7.3.1 ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- menuconfig`. |

---

### 3.3 Incremental build stamps (`build/.stamps/*.stamp`)

To keep repeated builds from taking unnecessarily long (especially the kernel and BlueZ), `build.sh` uses a mechanism of timestamps in the `build/.stamps/` directory driven by the `needs_rebuild` and `mark_built` functions:

```bash
needs_rebuild <stamp_name> <output_path> <input_paths...>
```

**Logic of `needs_rebuild`:**
1. If `FORCE=1` is set, it immediately returns `0` (rebuild needed).
2. If the output file/directory `<output_path>` does not exist **or** `build/.stamps/<stamp_name>.stamp` does not exist, it returns `0`.
3. For each input path in `<input_paths...>` it runs `find`, which looks for any regular file newer than the `.stamp` (`-newer "$stamp"`), **ignoring**:
   - directories: `.git`, `build`, `gen`, `.tmp_versions`
   - temporary/generated files: `*.o`, `*.ko`, `*.mod*`, `.*.cmd`, `*.d`, `modules.*`
4. If at least one newer file is found, it returns `0`; otherwise it returns `1` (the step is skipped). After a successful build, the `mark_built` function runs `touch "$STAMP_DIR/${1}.stamp"`.

**Overview of stamps in `build.sh`:**
* `kernel.stamp` — watches `build/uImage` against `.config`, `ev3-pru1.fw`, `arch/arm/boot/dts/ti/davinci`, `drivers`, `drivers/lego-linux-drivers` (separately, `find` does not follow the `drivers/lego` symlink), `kernel`, `mm`, `fs`, `net`, `include`, `sound`, `crypto`, `lib`, `init`.
* `firmware.stamp` — watches `kernel/linux-7.3.1/firmware/ev3-pru1.fw` against `firmware/pru-firmware/ev3-pru1` and the backup `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw`.
* `bt_minimal.stamp` — watches `rootfs_overlay/usr/libexec/bluetooth/bluetoothd` against `scripts/build_bt_minimal.sh`.
* `java.stamp` — watches `build/java/bricked.jar` against `system/ev3classes/src`, `system/java_samples/src`, `system/build_java.sh`, `system/libev3core/bindings/generate.py` and `system/libev3core/include/ev3/c_api.h`.
* `bootscr.stamp` — watches `build/boot.scr` against `boot.cmd`.

*(Note: `ev3-uart-ld` does not use a stamp but a direct comparison `ev3-uart-ld.c -nt build/bin/ev3-uart-ld`; `libev3native` calls `make clean` when `FORCE=1`.)*

---

### 3.4 Assembling `rootfs_staging` and checking libraries (`scripts/check_rootfs_libs.sh`)

The `populate_rootfs` function assembles the final root filesystem in `build/rootfs_staging/` in a strict order, so that freshly compiled artifacts are not overwritten by old files from the overlay:

1. It clears `build/rootfs_staging/` and creates the base FHS directories (`/bin`, `/sbin`, `/usr/bin`, `/usr/sbin`, `/usr/lib`, `/lib`, `/etc`, `/proc`, `/sys`, `/dev`, `/tmp` with mode `1777`, `/root`, `/var/run`, `/var/log`, `/home/root`, `/media/bootfs`).
2. It installs BusyBox (`build_busybox`).
3. It copies the `glibc` runtime from `$TOOLCHAIN_LIB_DIR` into `/lib/` and `libstdc++.so*` into `/usr/lib/`.
4. It copies into `/lib/modules/` only the modules matching the kernel version in `include/config/kernel.release`; if they are missing, the build fails.
5. **It applies `rootfs_overlay/`** — deliberately **before** copying the freshly compiled binaries and libraries.
6. It installs the PID 1 `ev3_init` as `/sbin/init`, the remaining binaries from `build/bin/` into `/usr/bin/` (and into `/home/root/bricked/bin/`), `libev3native.so` into `/usr/lib/` and `/home/root/bricked/lib/`, `libev3core.so`/`.a` and the headers into `/usr/include/ev3/`.
7. It also copies `libstdc++.so*` into `/lib/`, writes `/etc/ld.so.conf` and pre-creates the device nodes `/dev/input/event0` (`c 13 64`) and `/dev/fb0` (`c 29 0`). Before that, it installs the Java API with samples, Python and MicroPython (`scripts/install_python.sh`), SSH with Wi-Fi firmware (`scripts/install_network.sh`) and the debuggers (`scripts/install_debug.sh`). Finally, if a Java runtime is present, it creates the Java class archive (`scripts/build_java_cache.sh`).
8. It runs **`scripts/check_rootfs_libs.sh`**:
   - Finds all ELF files in `build/rootfs_staging` (`readelf -h`).
   - For each ELF, extracts all dependencies `Shared library: [...]` from `readelf -d`.
   - Checks that every required library exists in at least one of the search directories inside the staging rootfs:
     - `/lib`, `/usr/lib`, `/home/root/bricked/lib`
     - the library directories of a local Java runtime (`lib/arm`, `jli`, `client`), which is not part of the public tree
   - If any library is missing, it prints `MISSING: <binary> (<path>) needs <library>` and exits with status code `1` (which immediately stops the whole build before the image is created).

---

### 3.5 U-Boot script (`boot.cmd` -> `boot.scr`)

The source file `boot.cmd` in the repository root contains four commands for the U-Boot bootloader:

```text
setenv verify n
fatload mmc 0 0xc0007fc0 uImage
setenv bootargs "console=tty0 root=/dev/mmcblk0p2 rootfstype=ext4 rw rootwait panic=10 lpj=749568 printk.time=1 driver_async_probe=ohci-da8xx"
bootm 0xc0007fc0
```

* **`0xc0007fc0`**: The address in RAM where U-Boot loads `uImage`. Because `uImage` begins with a 64-byte U-Boot header (`0x40` B), the `zImage.dtb` payload itself ends up exactly at address `0xc0008000` (the same as `-a 0xc0008000 -e 0xc0008000` when calling `mkimage` in `build_kernel`).
* **`bootargs`**: Sets the console to `tty0`, the root partition to the second partition of the SD card (`/dev/mmcblk0p2`) in read/write mode (`rw`), waits for MMC initialization (`rootwait`) and reboots automatically after 10 s on a kernel panic (`panic=10`).
* **Faster boot**: `verify n` skips the checksum of the whole kernel (U-Boot computes it without the cache), `lpj` is a ready-made result of the delay-loop calibration for 300 MHz and the kernel is compressed with LZO, which decompresses faster than gzip. `driver_async_probe` prepares the USB controller concurrently with the card.
* **Compilation**: `mkimage -C none -A arm -T script -d boot.cmd build/boot.scr`.

---

### 3.6 Creating the 512 MiB SD card image (`build_image`)

The `build_image` function requires `root` privileges (for working with loop devices and `kpartx`) and creates the resulting file `output/bricked-ev3-os.img`:

1. **Raw image allocation:** `dd if=/dev/zero` of size `IMG_SIZE_MB` (default **512 MiB**).
2. **Partitioning (`parted --script`, `msdos` label):**
   - **Partition 1 (`EV3BOOT`):** `primary fat32`, range `1MiB` to `33MiB` (`1 + BOOT_SIZE_MB`, i.e. **32 MiB**), with the `boot on` flag set and formatted with `mkfs.vfat -F 32 -n EV3BOOT`.
   - **Partition 2 (`EV3ROOT`):** `primary ext4`, range `33MiB` to `100%` (the remaining ~479 MiB), formatted with `mkfs.ext4 -F -E lazy_itable_init=0,lazy_journal_init=0 -L EV3ROOT`.
3. **Attaching and filling the contents:**
   - `losetup -f --show` and `kpartx -av` expose the mappings `/dev/mapper/<loop>p1` and `p2`, which are mounted in temporary directories `/tmp/bricked_boot.XXXXXX` and `/tmp/bricked_root.XXXXXX`.
   - The complete contents of `build/rootfs_staging/` are copied to the `EV3ROOT` partition (`p2`).
   - `build/uImage`, `build/boot.scr` and (if present) `system/bootconfig/EV3BOOT.INI` are placed on the `EV3BOOT` partition (`p1`).
4. **Synchronization and safe cleanup:**
   - After `sync`, the `cleanup` handler always runs (even on error or on the `EXIT`, `INT`, `TERM` signals) and unmounts both partitions, removes the `kpartx -dv` mappings, releases the loop device with `losetup -d` and deletes the temporary directories.

