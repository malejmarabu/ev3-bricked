# Programs in C

| File | Program | What it does |
| :--- | :--- | :--- |
| `src/ev3_init.c` | `/sbin/init` | PID 1: mounts, starts the menu and then the services, restarts the menu, watches the battery, shuts down |
| `src/ev3shutdown.c` | `/usr/bin/shutdown` | Picture of the shutdown. From a console it asks PID 1 to shut down (`-r` restarts) |
| `src/ev3jrun.c` | `bricked/bin/jrun` | Starts Java programs |
| `src/ev3growfs.c` | `/usr/bin/ev3growfs` | Grows the root partition to the whole SD card at the first start |
| `src/lcd.c` | | Drawing on `/dev/fb0` for the animations |
| `include/bricked_anim.h` | | Animations of the start and the shutdown |
| `include/ev3led.h` | | Lights during the start and the shutdown |

`make` builds them into `../../build/bin`, the compiler is `arm-linux-gnueabi-gcc`. `libev3core` has to be built first, `make native` in the root directory does both.

How the start works, all keys of `EV3BOOT.INI` and the files in `/var/run` are described in [docs/03](../../docs/03-init-services-and-memory.md).
