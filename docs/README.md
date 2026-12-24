# Bricked EV3 OS documentation

Complete technical documentation for **Bricked EV3 OS** for **LEGO MINDSTORMS EV3** (TI AM1808 / ARM926EJ-S, 64 MiB RAM, Linux 7.3.1, its own PID 1 `ev3_init`, the C++20 `ev3menu` and a common API for C++, Python, MicroPython and Java).

The English guides are the main documentation. The original Czech versions are kept in [cs/](cs/README.md).

## Chapters

| # | Document | Contents |
|---|---|---|
| 1 | [01-architecture-and-build.md](./01-architecture-and-build.md) | Overall architecture, repository layout, `Makefile` and `build.sh`, incremental `.stamps` (`FORCE=1`), `check_rootfs_libs.sh`, `boot.cmd` and the 512 MiB SD card image |
| 2 | [02-kernel-device-tree-and-firmware.md](./02-kernel-device-tree-and-firmware.md) | Linux 7.3.1 configuration for 64 MiB RAM, device tree (`da850-lego-ev3.dts`), LEGO drivers, the USB `musb_gadget.c` fix and PRU1 firmware (`ev3-pru1.fw`) |
| 3 | [03-init-services-and-memory.md](./03-init-services-and-memory.md) | PID 1 `ev3_init`, `EV3BOOT.INI`, boot animation, battery supervisor, `/etc/init.d/` services (`S01devices`, `S90resize.bg`, `S30network.bg`, `S31link.bg`) and users |
| 4 | [04-network-bluetooth-and-usb.md](./04-network-bluetooth-and-usb.md) | Connecting the brick (USB, Wi-Fi, Bluetooth), `ev3netd`, the `ev3net` command, SSH, `ev3.local` and networking from a program |
| 5 | [05-ev3menu-and-ui.md](./05-ev3menu-and-ui.md) | The C++20 GUI `ev3menu`: the `main.cpp` loop, `Canvas` (178×128), `ScreenManager`, home, file browser, hardware and runner screens |
| 6 | [06-programming.md](./06-programming.md) | Common API overview, `ev3ctl`, motor regulation and tests |
| 7 | [07-python.md](./07-python.md) | Guide to Python and MicroPython |
| 8 | [08-java.md](./08-java.md) | Guide to Java |
| 9 | [09-cpp.md](./09-cpp.md) | Guide to C++ |
| 10 | [10-c.md](./10-c.md) | Guide to C and connecting another language |
| 11 | [11-computer-and-ide.md](./11-computer-and-ide.md) | The `ev3` command, VS Code and IntelliJ IDEA: uploading and running programs from a computer |
| 12 | [12-releasing.md](./12-releasing.md) | Publishing on GitHub and in the VS Code and JetBrains marketplaces |
| 13 | [13-android.md](./13-android.md) | The phone app: driving, programs and the display |

`make docs` builds the whole documentation, including the reference of all classes, into `output/docs/index.html`.

## Quick start

If you just want to use the brick, start with [11-computer-and-ide.md](./11-computer-and-ide.md) and the guide for your programming language ([Python](./07-python.md), [Java](./08-java.md), [C++](./09-cpp.md) or [C](./10-c.md)).

To build the system from source:

```bash
# Incremental build (skips unchanged components according to build/.stamps/)
sudo make all

# Forced complete rebuild
sudo make all FORCE=1
```

The resulting SD card image is written to `output/bricked-ev3-os.img`.

## License

Bricked EV3 OS is released under [GPL-3.0](../LICENSE); see [THIRD_PARTY.md](../THIRD_PARTY.md) for the other components. LEGO, MINDSTORMS and EV3 are trademarks of the LEGO Group, which does not sponsor, authorize or endorse this project.
