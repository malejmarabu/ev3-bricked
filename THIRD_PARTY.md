# Licenses

Bricked OS is under the **GNU General Public License, version 3** (file `LICENSE`), because its Java API
(`system/ev3classes`, `bricked.jar`) is based on leJOS EV3, which has this license. These parts have their own:

| Part | License | Where the source is |
| :--- | :--- | :--- |
| Linux 7.3.1 with changes for the EV3 | GPL-2.0 | submodule `kernel/linux-7.3.1` |
| Drivers of the EV3, based on ev3dev | GPL-2.0 | `drivers/lego-linux-drivers` |
| PRU firmware, based on ev3dev | notices in its files | `firmware/pru-firmware`, original at https://github.com/ev3dev/ev3dev-pru-firmware |
| BusyBox | GPL-2.0 | `busybox` |
| leJOS EV3 (base of the Java API) | GPL-3.0 | `system/ev3classes`, original at https://lejos.sourceforge.io |
| glibc, libstdc++, libgcc | LGPL-2.1+, GPL-3.0+ with the GCC exception | Debian, package `cross-toolchain-base`, `gcc-*-cross` |
| CPython 3.13, MicroPython 1.25 and their libraries | PSF-2.0, MIT and others | Debian 13, exact versions in `scripts/install_python.sh` |
| SSH server and Wi-Fi firmware | see the packages | Debian, exact versions in `scripts/install_network.sh` |
| gdbserver, libraries of the Java debugger from OpenJDK 8 | GPL-3.0+, GPL-2.0 with the Classpath exception | Debian, exact versions in `scripts/install_debug.sh` |
| BlueZ, D-Bus, GLib, ALSA, wpa_supplicant, libnl, ncurses, readline, PCRE2, expat, libffi | GPL-2.0+, AFL-2.1 or GPL-2.0+, LGPL-2.1+, BSD, MIT | binaries in `rootfs_overlay`, sources at the projects |
| Bluetooth firmware `TIInit_*.bts` | Texas Instruments, only for its chips | `rootfs_overlay/lib/firmware/ti-connectivity` |
| AndroidX, Jetpack Compose, Kotlin and its coroutines (in the app for Android) | Apache-2.0 | https://android.googlesource.com/platform/frameworks/support, https://github.com/JetBrains/kotlin |

The programs `ev3`, the extension for VS Code and the plugin for IntelliJ IDEA contain only parts of this project.

**Java** is not included. `ev3 java` downloads OpenJDK 8 (Azul Zulu, GPL-2.0 with the Classpath exception) from
https://www.azul.com and installs it on the brick. The runtime from Oracle works too, but it must not be given to others.

LEGO, MINDSTORMS and EV3 are trademarks of the LEGO Group, which does not sponsor, authorize or endorse this project.
