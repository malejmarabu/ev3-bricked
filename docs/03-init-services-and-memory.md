# Init system, services and memory management (Bricked EV3 OS)

This document describes the low-level userspace initialization of the **Bricked EV3 OS** for LEGO MINDSTORMS EV3 (TI AM1808 SoC, ARM926EJ-S @ 300 MHz, 64 MiB RAM). It covers the custom PID 1 process (`ev3_init`), native utilities, modular init scripts in `/etc/init.d/`, memory management (zram) and the system users and groups.

---

## 1. Boot sequence overview (PID 1: `ev3_init`)

The custom supervisor **`ev3_init`** ([system/native/src/ev3_init.c](../system/native/src/ev3_init.c)) replaces the standard SysV init / BusyBox init. It runs as **PID 1** and combines early filesystem initialization, power management (battery supervisor), the boot animation on the LCD, parallel service startup, GUI menu supervision and clean system shutdown.

```
Linux kernel
   │
   ▼ (exec /sbin/init -> ev3_init, PID 1)
1. PID 1 hygiene & environment variables (PATH, HOME, BRICKED_HOME)
   │
2. early_mounts(): /proc, /sys, /dev, /dev/pts, /dev/shm, /media/bootfs, /run -> /var/run
   │
3. release_console() + prepare_dev_nodes() (/dev/fb0, /dev/input/event0..1)
   │
4. open_logs() (/tmp/logfile + /media/bootfs/boot.log) & signal handlers
   │
5. Hardware (libev3core: green LED, reading HW-Rev, BT-MAC, battery voltage)
   │
6. load_boot_ini() (/media/bootfs/EV3BOOT.INI)
   │
   ├──► [BOOTANI=1] splash_thread (turns on the display, animation at low priority)
   │
7. Launch of the GUI menu (default /usr/bin/ev3menu)
   │   └── menu announces /var/run/menu_ready -> animation closes (0.4 s) -> menu draws itself
   │
8. run_init_services() (/etc/init.d/S##* in priority groups, max 2 at a time)
   │   └── /var/run/bootlock_done, start times and dmesg_boot.log to the card, threads for battery and watchdog
   │
9. Supervisor loop (reaping orphaned processes + restarting the menu after a crash)
   │
   ▼ (SIGUSR1/SIGUSR2/SIGPWR = poweroff, SIGINT/SIGTERM = reboot, or critical battery)
10. do_shutdown(): SIGTERM/SIGKILL to children -> stop motors -> dmesg.log -> shutdown animation -> umount bootfs -> reboot()
```

### 1.1 Early initialization and mounting of filesystems (`early_mounts`)

As PID 1 at startup, `ev3_init` performs the basic environment setup (`chdir("/")`, `umask(0)`) and sets the variables `PATH` (`/usr/local/bin:/usr/bin:/bin:/usr/local/sbin:/usr/sbin:/sbin:/home/root/bricked/bin`), `HOME=/home/root`, `USER=root` and `BRICKED_HOME=/home/root/bricked`.

The `early_mounts()` function then mounts the kernel pseudo-filesystems and partitions:

| Target | Source | FS type | Flags / note |
| :--- | :--- | :--- | :--- |
| `/proc` | `proc` | `proc` | Process and kernel information |
| `/sys` | `sysfs` | `sysfs` | Driver and device interface (e.g. `vtconsole`, `zram0`, `hci0`) |
| `/dev` | `devtmpfs` | `devtmpfs` | Dynamic device nodes |
| `/dev/pts` | `devpts` | `devpts` | Pseudoterminals (SSH, Bluetooth serial port) |
| `/dev/shm` | `tmpfs` | `tmpfs` | POSIX shared memory |
| `/media/bootfs` | `/dev/mmcblk0p1` | `vfat` | `MS_NOATIME`, `errors=continue` (FAT32 boot partition with `EV3BOOT.INI` and logs) |
| `/tmp` | *(directory)* | `tmpfs` / rootfs | Permissions `01777` |
| `/run` | `tmpfs` | `tmpfs` | `MS_NOSUID \| MS_NODEV`, `mode=0755`; subdirectory `/run/dbus` |
| `/var/run` | `/run` | symlink | If `/var/run` exists as a real directory, it is removed (`rmdir`) and replaced by a symlink to `/run` |

### 1.2 Releasing the console, device nodes and logging

- **`release_console()`**: Writes `"0"` to `/sys/class/vtconsole/vtcon0/bind` and `vtcon1/bind`. This detaches the text virtual console from the framebuffer so kernel messages (`printk`) do not overwrite the boot animation and GUI menu graphics on `/dev/fb0`.
- **`prepare_dev_nodes()`**: As a fallback for kernels without `devtmpfs`, creates character device nodes with `0666` permissions: `/dev/input/event0` (`13:64`), `/dev/input/event1` (`13:65`) and `/dev/fb0` (`29:0`). The display is turned on only by the animation or the menu, so PID 1 does not wait for it.
- **`install_update()`**: When `/.update/state` exists, installs an update prepared by a computer ([update.c](../system/native/src/update.c)) and starts again; after a kernel change it reboots the brick. Nothing else is running at that point. It keeps the old files in `/.update/old` until the menu has worked for 10 s. If that fails three times, it puts them back. `ev3_init` is built statically for this reason: it starts even with a half-replaced C library.
- **`open_logs()`**: Opens two logging descriptors with the `O_APPEND` flag (so writes from forked processes do not overwrite each other):
  - `/tmp/logfile` — volatile log in RAM (always available, survives unmounting `bootfs`).
  - `/media/bootfs/boot.log` — persistent log on the SD card (if `/media/bootfs` is mounted).
  - Every line has a timestamp from `CLOCK_MONOTONIC` relative to the start of `ev3_init` (format `[   1.234] [INFO ] ...`).
- **Clearing flags from the previous boot**: Before starting the services, `ev3_init` removes the files `/var/run/bootlock_done`, `/var/run/boot_progress`, `/var/run/menu_ready` and `/var/run/menu_heartbeat`.

### 1.3 Parsing `EV3BOOT.INI` (`system/bootconfig/`)

The configuration file [system/bootconfig/EV3BOOT.INI](../system/bootconfig/EV3BOOT.INI) is located on the FAT32 partition of the SD card (`/media/bootfs/EV3BOOT.INI`), so the user can easily edit it even from a PC without having to touch the ext4 rootfs.

The `load_boot_ini()` function in `ev3_init.c` ignores empty lines, comments (`#`, `;`) and sections (`[`), trims whitespace and compares keys case-insensitively (`strcasecmp`):

| Key | Default in `ev3_init.c` | Default in `EV3BOOT.INI` | Meaning and handling |
| :--- | :--- | :--- | :--- |
| `MENU` | `/usr/bin/ev3menu` | `/usr/bin/ev3menu` | Path to the executable binary or script of the GUI menu. There is no fallback target — if it fails, the brick shuts down safely. |
| `DEBUG` | `1` | `0` | `0` = production mode (suppresses `LOG_LEVEL_DEBUG` and periodic writing of `dmesg` to the SD card). `1` = enables `g_verbose` and diagnostics. |
| `WATCHDOG` | `0` | `1` | `1` = when `ev3menu` does not refresh `/var/run/menu_heartbeat` for 60 s, `ev3_init` stops the motors and restarts the menu. |
| `BOOTANI` | `0` | `0` | `1` = shows the animation while the menu is loading (the menu is then 0.4 s later); `0` = the screen stays blank until the menu appears. |
| `SHUTDOWNANI` | `0` | `0` | `1` = shows the animation before shutdown (shutdown takes about 4 s longer); `0` = the screen goes blank and the brick turns off as soon as the programs end. |
| `JVM_MEMORY` | `""` | `-Xmx32m` | Maximum memory for Java objects. |
| `JVM_OPTS` | `""` | *(empty)* | Additional JVM options. None of the tested settings sped up the start. |

`ev3_init` combines the `JVM_MEMORY` and `JVM_OPTS` values into the **`EXTRA_JVM_OPTS`** environment variable, which the native `jrun` launcher then reads.

The `EV3BOOT.INI` file also documents / uses the following keys for other system components:
- `LOG=prod` — the `ev3_init` logging level: `quiet` (errors only), `prod` (warnings and errors), `info`, `debug`/`trace`. `DEBUG=1` takes precedence and turns everything on.
- `CLASSES_JAR` — a custom version of `bricked.jar`; a relative path is relative to the FAT partition. It is passed to `jrun` via `EXTRA_CLASSPATH`. Java then does not use the class archive and starts more slowly.
- `DEV_PASSWORD` — password of the root user for SSH. It is used once and deleted from the file.

### 1.4 Fast start and animation

The brick has one processor and a slow card. That is why the menu is started first and on its own, with the services only after it. Nothing waits for the animation.

1. The very first step of `ev3_init` is preloading the menu from the card (`preload_menu()`). The card is read while PID 1 mounts the partitions.
2. `ev3_init` creates the lock `/var/run/boot_anim.lock` and starts `splash_thread()` at low priority. The thread turns on the display (the controller needs about 0.3 s for that) and assembles the word **BRICKED** from bricks ([bricked_anim.h](../system/native/include/bricked_anim.h)).
3. The menu is launched in parallel. The indicator aims first for 60 %. When the menu is loaded from the card (`/var/run/boot_progress`), it aims for 90 %, and when it is ready (`/var/run/menu_ready`), it runs to the end.
4. The word collapses into the centre in 0.4 s, the lock disappears and the menu appears. The services are already starting during that, so no time is lost. Without the animation (`BOOTANI=0`), the menu is visible about 0.4 s earlier.

When `MENU` names a program other than the default menu (or the `startmenu` script), the services start first and the program only afterwards. It may need the sensors right away.

The **start times** are in `/run/boot_times`, in `boot.log` on the card and in `EV3REPORT.TXT`. They are measured from kernel start:

```text
  1.98 s  PID 1
  2.02 s  display on
  2.53 s  services started
  2.54 s  menu on the display
```

These numbers are from the emulator; the brick is slower. The times of individual drivers are shown by `dmesg` (option `printk.time=1`).

**Blank screen:** the kernel has two framebuffers, and the display is turned on with the contents of the one that was zeroed, i.e. black. `drm_fbdev_dma.c` therefore whitens both at the start.

### 1.5 Battery supervisor (`battery_supervisor_thread`)

The `battery_supervisor_thread` thread protects the battery from over-discharge and the hardware from DC/DC converter instability. It determines the battery type through `ev3_c_battery_is_rechargeable()` (`libev3core`):

| Battery chemistry | Critical threshold (`crit_mv`) | Note |
| :--- | :--- | :--- |
| **Li-ion** (original EV3 7.4 V battery) | **6,100 mV** (~3.05 V/cell) | Protection against irreversible cell damage |
| **Alkaline / NiMH** (6× AA) | **5,400 mV** (0.90 V/cell) | Below this threshold the DC/DC loses regulation |

- **Measurement interval**: every **3 seconds**.
- **Debounce against motor spikes**: the voltage drop must persist for **3 consecutive measurements** (9 seconds) to filter out short drops during motor start-up.
- **Action in the critical state**: plays a two-tone warning (`440 Hz` for 200 ms, `330 Hz` for 400 ms) and sends PID 1 the signal `SIGUSR1`. The shutdown is then performed by the main thread, so it does not start the menu again in the meantime.

### 1.6 Starting services `/etc/init.d/` (`run_init_services`)

1. `discover_services()` scans `/etc/init.d/` and loads up to `MAX_SERVICES` (64) scripts matching the pattern `S<prio>*` (e.g. `S01devices`, `S30network.bg`). Scripts ending in `.bg` are marked `is_daemon = true`.
2. The scripts are sorted in ascending order of numeric priority and alphabetically by name (`qsort`).
3. Services with the same priority run as a group in a sliding window of at most **`MAX_PARALLEL = 2`** foreground processes at a time:
   - Each service is started via `fork()` + `execl("/bin/sh", "sh", path, "start", NULL)`, with `stdout` and `stderr` redirected to `/tmp/logfile`.
   - `.bg` services are started and the following ones do not wait for them.
   - Foreground services have a safety limit of **20 s** (`SERVICE_TIMEOUT_S`) — if a script hangs, `ev3_init` kills it with `SIGKILL` so it does not block the boot.

### 1.7 Launching the GUI menu, supervision (watchdog) and clean shutdown

- **Start GUI**: see 1.4. The menu output is logged to `/media/bootfs/menu.log`.
- **Supervisor loop (`supervise_menu`)**: PID 1 continuously reaps (`waitpid(-1, ...)`) all orphaned processes and watches the menu PID:
  - If the menu exits with return code `127` in less than 2 s (the binary does not exist / cannot be executed), the system shuts down.
  - If `/var/run/menuexit` exists or shutdown has been requested, the supervisor ends.
  - On a menu crash, `restart_count` is counted (reset when the run was > 30 s). At > 1 crash it waits 1 s; at > 5 crashes in a row it inserts a 10 s pause (cooldown) and continues restarting.
- **Signals and `do_shutdown()`**:
  - Signal handlers are *async-signal-safe* (they only set `volatile sig_atomic_t` without `SA_RESTART`, so `waitpid` returns `EINTR` immediately):
    - `SIGUSR1`, `SIGUSR2`, `SIGPWR` → shutdown (`poweroff`)
    - `SIGINT`, `SIGTERM` → restart (`reboot`)
  - Only the main thread calls `do_shutdown(reboot_mode)`:
    1. `terminate_children(3000)`: sends `SIGTERM` to all processes (`kill(-1, SIGTERM)`), waits up to **3,000 ms** (`SHUTDOWN_GRACE_MS`), then sends `SIGKILL` and waits up to **500 ms** (`SHUTDOWN_KILL_MS`).
    2. Emergency-stops all motors (ports 4–7, Coast mode). The LEDs blink from the start of shutdown (red; orange on restart).
    3. Writes the final `dmesg` to `/media/bootfs/dmesg.log` and calls `sync()`.
    4. Clears the display or, with `SHUTDOWNANI=1`, runs the graphical utility `/usr/bin/shutdown` with the `-r` or `-h` switch.
    5. Closes `/media/bootfs/boot.log`, unmounts `/media/bootfs` (`umount` with emergency `MNT_DETACH`) and calls the kernel `reboot(RB_AUTOBOOT)` or `reboot(RB_POWER_OFF)`.

---

## 2. Native utilities (`system/native/`) and `startmenu`

The set of native tools in [system/native/Makefile](../system/native/Makefile) is cross-compiled with `arm-linux-gnueabi-gcc` (`-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O2 -std=gnu99`) and statically linked with `libev3core.a` into `build/bin/`.

### 2.1 `shutdown` (`ev3shutdown.c`)

The [system/native/src/ev3shutdown.c](../system/native/src/ev3shutdown.c) utility provides the graphical animation on shutdown and restart:

- **Modes**: the default is shutdown (`-h`, `halt`, `poweroff`); restart is selected with the argument `-r`, `reboot`, `--reboot` or a binary name containing `reboot`.
- **LED indication**: orange blinking on restart, red on shutdown.
- **Animation**: opens `/dev/fb0` (`lcd_open()`) and runs `anim_shutdown_sequence()` (bricks expanding from the centre, filling and a 900 ms draining of the indicator, bricks falling down off the display).
- **Termination**: it shows the animation only when started by PID 1, which then unmounts the card and turns the brick off. The `shutdown` command from a console only sends PID 1 a signal, so even then the programs end and the card is unmounted properly.

### 2.2 `jrun` (`ev3jrun.c`)

[system/native/src/ev3jrun.c](../system/native/src/ev3jrun.c) starts Java programs. It reads the main class from the jar and starts the JVM:

```text
java [EXTRA_JVM_OPTS] -Xbootclasspath/a:<bricked.jar> -classpath <program> <main class> <arguments>
```

### 2.3 Drawing (`lcd.c`)

`lcd.c` draws the animations to `/dev/fb0`, whether it has 32 bits per pixel (DRM, `XRGB8888`) or one (older fbdev). It sends only the rows that changed to the display.

### 2.4 The `startmenu` script (`rootfs_overlay/home/root/bricked/bin/startmenu`)

The startup script [rootfs_overlay/home/root/bricked/bin/startmenu](../rootfs_overlay/home/root/bricked/bin/startmenu) has been kept for older `EV3BOOT.INI` files that name it in `MENU`. The current `EV3BOOT.INI` starts `/usr/bin/ev3menu` directly. `ev3_init` treats the script as the default menu; the script itself only hands over to the menu:

```sh
exec /usr/bin/ev3menu
```

---

## 3. Modular init scripts (`rootfs_overlay/etc/init.d/`)

The scripts are run by the `ev3_init` daemon in order of numeric priority. The `.bg` suffix means starting in the background without blocking the boot.

### 3.1 `S01devices` — Devices, UART sensors, zram0 swap and CPUFreq

The script [rootfs_overlay/etc/init.d/S01devices](../rootfs_overlay/etc/init.d/S01devices) prepares the basic hardware and memory environment. The menu is already running by then; `/proc`, `/sys`, `/dev`, `/run` and the SD card are mounted by `ev3_init` (see 1.1):

- **Directories and device links**: creates `/run/dbus`, `/var/lib/dbus`, `/var/log` and `/dev/input/by-path`, sets the permissions of `/tmp` to `1777` and makes links in `/dev/input/by-path/` for the buttons (`event1` → `platform-gpio-keys.0-event`, `platform-gpio_keys-event`) and sound (`event0` → `platform-sound-event`).
- **UART sensors (`ev3-uart-ld`)**: starts `/usr/bin/ev3-uart-ld` in the background. The daemon attaches the kernel line discipline `N_LEGOEV3` (number `29`) to the sensor UART ports.
- **Compressed swap in RAM (`zram0`)**: to prevent OOM (Out-Of-Memory) on the 64 MiB EV3 RAM it loads the modules `lzo_compress`, `lzo_decompress`, `zsmalloc` and `zram`, and sets:
  - Compression algorithm: **`lzo-rle`** (`/sys/block/zram0/comp_algorithm`)
  - Disk size: **`25165824` B (24 MiB)** (`/sys/block/zram0/disksize`)
  - Initialization and activation: `mkswap /dev/zram0 && swapon /dev/zram0`
  - Kernel parameters (`sysctl`): **`vm.swappiness=80`** (more aggressive moving of inactive pages to compressed zram) and **`vm.vfs_cache_pressure=150`** (faster release of the inode/dentry cache in favour of applications).
- **CPU frequency scaling**: loads only the `cpufreq-dt` module; the kernel loads the governor module by itself. If `/sys/devices/system/cpu/cpu0/cpufreq` exists, it reads `gov=` from `/etc/ev3menu.conf` and writes that governor to `scaling_governor` (the menu's default is `ondemand`; `performance` is the fallback when the write fails).

### 3.2 `S90resize.bg` — Growing the partition on first boot (in the background)

On first start (if the flag file `/media/bootfs/.resized` does not exist and `/dev/mmcblk0p2` exists), the script [rootfs_overlay/etc/init.d/S90resize.bg](../rootfs_overlay/etc/init.d/S90resize.bg) expands the second partition (`/dev/mmcblk0p2`) to the full remaining capacity of the SD card:

1. It runs the native tool `ev3growfs` (`system/native/src/ev3growfs.c`), so the image does not need `sfdisk` or `resize2fs`.
2. It adjusts the partition size in the MBR and informs the kernel via `BLKPG_RESIZE_PARTITION` (this works even for a mounted partition, unlike `partprobe`).
3. It grows ext4 online via `EXT4_IOC_RESIZE_FS`.
4. It creates `/media/bootfs/.resized` only on success. After a failure the attempt is repeated on the next boot.

### 3.3 `S30network.bg` — Network

The script [rootfs_overlay/etc/init.d/S30network.bg](../rootfs_overlay/etc/init.d/S30network.bg) starts the `ev3netd` service in the background; it takes care of USB, Wi-Fi, Bluetooth and SSH. If it crashes, the script starts it again. Details are in [chapter 04](./04-network-bluetooth-and-usb.md).

### 3.4 `S31link.bg` — Programs from a computer

The script [rootfs_overlay/etc/init.d/S31link.bg](../rootfs_overlay/etc/init.d/S31link.bg) starts the `ev3link` service, through which the `ev3` command, VS Code and IntelliJ IDEA upload and run programs. It waits 3 seconds so as not to delay the menu start. Instructions are in [chapter 11](./11-computer-and-ide.md).

---

## 4. System users and groups

The identity configuration is minimalist and is defined in [rootfs_overlay/etc/passwd](../rootfs_overlay/etc/passwd) and [rootfs_overlay/etc/group](../rootfs_overlay/etc/group).

### 4.1 Users (`/etc/passwd`)

| User | UID | GID | Description | Home directory | Shell |
| :--- | :---: | :---: | :--- | :--- | :--- |
| `root` | 0 | 0 | System administrator and GUI menu | `/home/root` | `/bin/sh` |
| `daemon` | 1 | 1 | System daemons | `/usr/sbin` | `/bin/sh` |
| `bin` | 2 | 2 | Ownership of system binaries | `/bin` | `/bin/sh` |
| `sys` | 3 | 3 | System files and devices | `/dev` | `/bin/sh` |
| **`messagebus`** | **100** | **101** | **D-Bus system bus** | `/var/run/dbus` | `/bin/false` |
| `nobody` | 65534 | 65534 | Unprivileged account | `/nonexistent` | `/bin/false` |

### 4.2 Groups (`/etc/group`)

| Group | GID | Purpose |
| :--- | :---: | :--- |
| `root` | 0 | Administrative group |
| `daemon` | 1 | Group for daemons |
| `bin` | 2 | System executables |
| `sys` | 3 | System devices |
| `adm` | 4 | Reading system logs |
| `tty` | 5 | Terminal devices |
| `disk` | 6 | Block devices |
| `dialout` | 20 | Serial ports (UART) |
| `audio` | 29 | Audio devices (`/dev/snd`) |
| `input` | 100 | Input devices (`/dev/input`) |
| **`messagebus`** | **101** | **Primary group of the D-Bus daemon** |
| `nogroup` | 65534 | Unprivileged group for `nobody` |

> **The role of the `messagebus` account (UID 100 / GID 101):** The system bus configuration in [rootfs_overlay/etc/dbus-1/system.conf](../rootfs_overlay/etc/dbus-1/system.conf) contains the directive `<user>messagebus</user>`. After opening the socket `/var/run/dbus/system_bus_socket`, `dbus-daemon --system` therefore drops `root` privileges and runs as the unprivileged user `messagebus`. Without this user and group in `/etc/passwd` and `/etc/group`, D-Bus would fail at startup, which would in turn prevent initialization of the Bluetooth daemon `bluetoothd`.
