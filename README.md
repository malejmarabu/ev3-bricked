# Bricked OS for EV3

A small and fast Linux for the LEGO MINDSTORMS EV3 brick, with tools that make programming it as easy as programming your computer: press one button in the editor and the program runs on the brick, with breakpoints.

![The brick in VS Code](tools/vscode/images/panel.png)

- **Python, MicroPython, Java, C++ and C** with one API: `Motor(Port.A).run_angle(360)`
- **VS Code and IntelliJ IDEA**: run, debug, live display, motors, sensors and files of the brick
- **App for Android**: build your own remote control with joysticks, sliders, a wheel or tilting and drive with a delay of a few milliseconds. It also runs programs and shows the display
- **USB, Wi-Fi and Bluetooth** without any setup, SSH
- **Updates** without the SD card. A version that does not work is replaced by the old one
- Linux 7.3.1, starts from an SD card, the original firmware in the brick stays

## Start

1. Download `bricked-<version>.img.zip` from [Releases](../../releases), unzip it and write the image to an SD card (2 GB or more), for example with balenaEtcher.
2. Put the card into the brick and switch it on.
3. Install the extension **EV3 Bricked OS** in VS Code or the plugin of the same name in IntelliJ IDEA. Without an editor use the command `ev3` from `ev3-tool-<version>.zip` (`python install.py`).
4. Connect the USB cable, or pair the brick over Bluetooth, and run the first program:

```bash
ev3 new python robot
ev3 run robot
```

```python
from ev3core import *
Motor(Port.A).run_angle(360)
Sound.beep()
```

To drive with a phone, install `ev3-bricked-<version>.apk` from [Releases](../../releases) and pair the brick in it. The phone needs Android 8 or newer.

![Driving with a phone](tools/android/images/drive.png)

**Java** is installed on the brick once: `ev3 java` downloads OpenJDK 8 from Azul and copies it there. The API `dev.bricked.*` is based on leJOS EV3, but programs for leJOS have to be changed and compiled again.

## Documentation

The guides are in English: [computer, VS Code and IntelliJ IDEA](docs/11-computer-and-ide.md), [Python and MicroPython](docs/07-python.md), [Java](docs/08-java.md), [C++](docs/09-cpp.md), [C](docs/10-c.md), [app for Android](docs/13-android.md), [networking](docs/04-network-bluetooth-and-usb.md) and [the rest](docs/README.md). `make docs` builds them together with a reference of all classes. SSH works after a password is set in *Network > Remote Access > Set password* on the brick. The Czech originals are in [docs/cs](docs/cs/README.md).

## License

[GPL-3.0](LICENSE), parts of others are in [THIRD_PARTY.md](THIRD_PARTY.md). LEGO, MINDSTORMS and EV3 are trademarks of the LEGO Group, which does not sponsor, authorize or endorse this project.

---

# Building it from source

```bash
git clone --recursive https://github.com/malejmarabu/ev3-bricked.git
```

## 1. Project Directory Structure

```text
ev3-bricked/
|-- boot.cmd                 # U-Boot boot script source template
|-- build.sh                 # Master build engine (orchestrates all compilation & image tasks)
|-- Makefile                 # Convenient developer entrypoint targets
|-- README.md                # Project documentation & overview
|-- docs/                    # Guides and technical documentation (English; Czech originals in docs/cs)
|-- firmware/                # PRU1 firmware source (pru-firmware/ev3-pru1)
|-- scripts/                 # Build, packaging, documentation, testing and publishing helpers
|-- tools/                   # ev3 command, editor extensions, Android app and their tests
|-- busybox/                 # BusyBox source tree (custom lightweight core utilities)
|   |-- configs/             # BusyBox configuration files
|   |-- coreutils/           # Basic CLI implementations
|   |-- networking/          # Network tools (udhcpc, ifconfig, etc.)
|   `-- ...
|-- drivers/
|   `-- lego-linux-drivers/  # Upstream & adapted EV3 kernel driver subsystem
|       |-- core/            # Core EV3 sensor/motor subsystem drivers
|       |-- ev3/             # EV3 platform-specific hardware drivers
|       |-- motors/          # Tacho-motor, DC-motor, and servo drivers
|       |-- sensors/         # Sensor class drivers (I2C, UART, analog)
|       `-- ...
|-- kernel/
|   `-- linux-7.3.1/         # Linux Kernel 7.3.1 source tree configured for DA850/AM1808 (submodule)
|-- output/
|   `-- bricked-ev3-os.img     # Generated 512MB bootable SD card image
|-- rootfs_overlay/          # Skeleton overlay merged into the root filesystem
|   |-- etc/
|   |   |-- default/         # Service defaults (BRICKED_HOME)
|   |   `-- init.d/          # SysV / BusyBox init scripts (S01-S31 services)
|   |-- home/
|   |   `-- root/            # Root home
|   |-- lib/
|   |   |-- firmware/        # Hardware firmware (TI CC2564 BT, PRU suart)
|   |   `-- *.so*            # Shared libraries (glibc resolver, nss)
|   |-- sbin/                # System administrative binaries
|   `-- usr/
|       |-- bin/             # User binaries (bluetoothctl, aplay, rfcomm, etc.)
|       |-- lib/             # Shared system libraries (glib, dbus, alsa, etc.)
|       |-- libexec/         # Internal daemons (bluetoothd)
|       |-- sbin/            # Networking daemons (wpa_supplicant)
|       `-- share/           # Shared utility assets and scripts
`-- system/
    |-- libev3core/          # C++20 hardware library with a C ABI, used by all languages
    |   `-- bindings/        # Python and MicroPython module ev3core
    |-- libev3native/        # JNI binding of libev3core for Java
    |-- ev3classes/          # Java API dev.bricked.* (based on leJOS) and its tests
    |-- java_samples/        # Sample programs in Java
    |-- python_samples/      # Sample programs in Python
    |-- ev3netd/             # Network service: USB, Wi-Fi, Bluetooth, SSH
    |-- native/              # Minimal standalone C system daemons and utilities
    |   |-- Makefile         # Cross-compilation rules for native tools
    |   |-- README.md        # Deep dive technical documentation for native daemons
    |   `-- src/             # Sources (ev3_init, ev3jrun, ev3growfs, ev3shutdown)
    `-- ev3-menu/            # Modern C++20 UI / menu system
        |-- include/         # UI engine and widget headers
        `-- src/             # UI engine implementation
```

---

## 2. Prerequisites & Toolchain

The build system requires an ARMv5TEJ cross-compiler toolchain and host build utilities:

```bash
# Debian / Ubuntu / Kali:
sudo apt-get update
sudo apt-get install -y gcc-arm-linux-gnueabi g++-arm-linux-gnueabi \
    build-essential u-boot-tools libncurses-dev bison flex libssl-dev \
    bc dosfstools e2fsprogs parted kpartx cmake curl unzip \
    default-jdk-headless qemu-user
```

- **Architecture:** ARMv5TEJ (`arm926ej-s`)
- **Cross-Compiler:** `arm-linux-gnueabi-gcc` / `arm-linux-gnueabi-g++`

---

## 3. Build Instructions (Makefile & build.sh)

The build pipeline can be driven either via standard `make` targets or directly through `build.sh`.

### Available Makefile Targets

| Command | Action |
| :--- | :--- |
| `make all` | Compiles the entire system from source (kernel, drivers, busybox, native tools) and outputs `output/bricked-ev3-os.img`. |
| `make kernel` | Compiles Linux 7.3.1 `zImage`, builds the device tree `da850-lego-ev3.dtb`, and packages `uImage`. |
| `make drivers` | Reports the state of the LEGO drivers; they are built together with the kernel. |
| `make firmware` | Prepares the PRU1 firmware (`ev3-pru1.fw`), building it when TI's PRU compiler is available. |
| `make busybox` | Compiles BusyBox utilities using the predefined configuration. |
| `make native` | Cross-compiles `libev3core`, `ev3menu`, `libev3native`, `ev3netd`, `ev3ctl` and the programs in `system/native`. |
| `make java` | Builds the Java API (`bricked.jar`) and the samples. |
| `make bootscr` | Generates the U-Boot `boot.scr` image script using `mkimage`. |
| `make image` | Combines staging rootfs, overlays, kernel, and boot files into a 512MB dual-partition SD card image. |
| `make update` | Builds `output/bricked-<version>.ev3update` for updating a brick without the SD card (a part of `make all`). |
| `make release` | Prepares the files for a release on GitHub in `output/release`, without Java. |
| `make android` | Builds the app for Android phones in `output/tools`. |
| `make tools` | Builds the command `ev3` and the extensions of VS Code and IntelliJ IDEA in `output/tools`. |
| `make docs` | Builds the documentation of all languages in `output/docs`. |
| `make menuconfig` | Opens the kernel ncurses configuration menu (`make -C kernel/linux-7.3.1 ... menuconfig`). |
| `make clean` | Removes intermediate build directories (`build/`) and temporary build artifacts. |

### Using `./build.sh` Directly

`build.sh` supports fine-grained steps and overrides:

```bash
# Full build
./build.sh all

# Build only native components
./build.sh native

# Assemble root filesystem and generate raw image
./build.sh image

# Clean workspace
./build.sh clean
```

---

## 4. Boot Architecture & Runtime Flow

### Storage Partition Layout
The SD card image (`output/bricked-ev3-os.img`) is formatted into two partitions:
1. **Partition 1 (FAT32, ~32MB):**
   - `uImage` - Linux kernel with appended device tree.
   - `boot.scr` - U-Boot script that configures bootargs (`console=tty0 root=/dev/mmcblk0p2 rootfstype=ext4 rw rootwait panic=10 ...`).
   - `EV3BOOT.INI` - Optional text configuration for boot options and menu selection.
2. **Partition 2 (EXT4, ~480MB):**
   - Full root filesystem (`/`), containing `/bin`, `/sbin`, `/usr`, `/lib`, `/etc`, and `/home`.

### Startup Sequence (`/sbin/init` -> `ev3_init`)
1. **Kernel Boot:** Kernel mounts rootfs (`/dev/mmcblk0p2`) and invokes `/sbin/init` (`ev3_init`).
2. **Mounts & Logging:** Mounts `/proc`, `/sys`, `/dev`, `/dev/pts`, and `/run`. Logs go to `/tmp/logfile` and `boot.log` on the SD card.
3. **Menu:** Starts first and alone, the services come after it. An animated logo is shown before it with `BOOTANI=1`.
4. **Hardware Initialization:**
   - Detects brick model and displays battery voltage.
   - Sets the LEDs.
   - Checks `/media/bootfs/EV3BOOT.INI` for user overrides or recovery modes.
5. **Services Startup:** Runs `/etc/init.d/S*` scripts:
   - `S01devices`: Sysfs permissions and EV3 device nodes.
   - `S90resize.bg`: Auto-expands EXT4 partition on first boot, in the background.
   - `S30network.bg`: `ev3netd`, which runs USB, Wi-Fi, Bluetooth and SSH.
   - `S31link.bg`: `ev3link`, which uploads and runs programs from a computer (the `ev3` command, VS Code and IntelliJ IDEA).
6. **Supervision:** Restarts the menu when it ends or freezes, and watches the battery.

---

## 5. EXT4 Rootfs Pipeline & Lineage (Raw Source to Final Rootfs)

This section details how the root filesystem (`EV3ROOT`, EXT4 partition) is constructed stage-by-stage from source repositories and precompiled components during the `./build.sh image` step.

### Pipeline Stages

```text
[1. BusyBox Source] --------+
    (busybox/)              |
                            v
[2. Toolchain GLIBC] ---> [Staging Area] <--- [5. Rootfs Overlay]
    (arm-linux-gnueabi)   (build/rootfs_staging)   (rootfs_overlay/)
                            ^         ^
[3. Native Daemons] --------+         |
    (system/native)                   +------ [6. Kernel Modules]
[4. Hardware Lib] ----------+                 (kernel/linux-7.3.1)
    (system/libev3native)
```

### Component Lineage Map

| Target Path on EXT4 Rootfs | Source Component / Repository | Build Artifact & Description |
| :--- | :--- | :--- |
| `/bin/busybox`, `/bin/*`, `/sbin/*` | `busybox/` (from source) | Pure POSIX utilities (`sh`, `ls`, `cat`, `ip`, `mount`, `grep`, `mknod`) installed into `/bin`, `/sbin`, `/usr/bin`. |
| `/sbin/init` | `system/native/src/ev3_init.c` | Custom PID 1 init daemon with parallel service runner and splash sync. |
| `/usr/bin/shutdown` | `system/native/src/ev3shutdown.c` | Clean halt/reboot handler and shutdown screen. |
| `/usr/lib/libev3core.so`, `/usr/lib/libev3native.so` | `system/libev3core/`, `system/libev3native/` | Hardware library for all languages and its Java binding. |
| `/usr/bin/ev3netd`, `/usr/bin/ev3net` | `system/ev3netd/` | Network service and its command line tool. |
| `/usr/bin/ev3menu` | `system/ev3-menu/` | Modern C++20 reactive UI menu for the brick. |
| `/usr/bin/python3`, `/usr/bin/micropython` | `scripts/install_python.sh` | CPython 3.13 and MicroPython 1.25 from Debian 13 armel, with the module `ev3core`. |
| `/lib/ld-linux.so.3`, `/lib/libc.so.6` | Host GNU Toolchain (`arm-linux-gnueabi`) | Dynamic linker and standard C/POSIX runtime libraries. |
| `/lib/modules/7.3.1-g…/` | `kernel/linux-7.3.1/` | Out-of-tree and modular drivers (`modules.dep`, loadable `.ko` files). |
| `/lib/firmware/ti-connectivity/` | `rootfs_overlay/lib/firmware/` | Bluetooth CC2564 firmware patch RAM (`TIInit_6.2.31.bts`). |
| `/etc/init.d/S*` | `rootfs_overlay/etc/init.d/` | Service scripts: `S01devices`, `S90resize.bg`, `S30network.bg`. |
| `/home/root/bricked/` | `rootfs_overlay/home/root/bricked/`, `system/build_java.sh` | Java API (`bricked.jar`), samples. |
| `/home/root/bricked/programs/` | created by `build.sh` | User application directory. |

### EXT4 Image Assembly Workflow

1. **Wipe & Stage:** `build/rootfs_staging` is created and populated with `busybox install`.
2. **Toolchain Ingestion:** Glibc runtime libraries and dynamic linker are copied from the toolchain path.
3. **Native Compilation Injection:** Binaries compiled in `system/native/` and `system/libev3native/` overwrite default symlinks.
4. **Overlay Merging:** `rootfs_overlay/` is copied onto staging to supply configs, scripts, firmware, and user homes.
5. **Disk Partitioning & Formatting:** A 512 MB raw image is partitioned with MBR (`p1` FAT32 32MB, `p2` EXT4 480MB) and formatted with `mkfs.ext4 -F -E lazy_itable_init=0,lazy_journal_init=0 -L EV3ROOT`.
6. **Mount & Synchronize:** Partition 2 is mounted via loop device (`/dev/loopXp2`) and the staged filesystem is copied with exact permissions preserved.

---

## 6. Configuration & Arguments

### Boot Configuration: `EV3BOOT.INI`
Located on the FAT32 boot partition (`/media/bootfs/EV3BOOT.INI`):
```ini
# Select default UI / menu system
MENU=/usr/bin/ev3menu

# Console log verbosity
DEBUG=0
```

### Native Binary Arguments

#### `shutdown`
Asks PID 1 to stop all programs, unmount the SD card and switch the brick off:
- `shutdown`: Power off the EV3 brick.
- `shutdown -r`: Reboot the EV3 brick.

---

## 7. System Logs

All logs are preserved for diagnostics and debugging:
- `/tmp/logfile` - Output of PID 1 and of the services.
- `/media/bootfs/boot.log`, `menu.log` - The same on the SD card, and the output of the menu.
- `/media/bootfs/dmesg_boot.log`, `dmesg.log` - Messages of the kernel after the start and before the shutdown.
