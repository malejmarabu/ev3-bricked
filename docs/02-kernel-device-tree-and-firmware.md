# Linux 7.3.1 kernel, Device Tree, EV3 drivers and PRU firmware

This document describes the low-level layer of **Bricked EV3 OS**: the configuration of the Linux `7.3.1` kernel optimized for 64 MiB RAM, the hardware description in the Device Tree (`da850-lego-ev3.dts`), the EV3-specific drivers and fixes for LEGO MINDSTORMS EV3, and building the firmware for the PRU1 coprocessor, which reads the encoders, controls the LEDs and regulates motor power.

---

## 1. Linux 7.3.1 kernel configuration (`kernel/linux-7.3.1/.config`)

The TI AM1808 / DA850 processor (`arm926ej-s`) on the EV3 brick has only **64 MiB of RAM** (`0x4000000` B starting at address `0xc0000000`). The kernel configuration therefore minimizes static RAM usage and the size of the resulting image.

### 1.1 Memory and image size optimizations

| Configuration option | Value | Purpose and impact |
| :--- | :--- | :--- |
| `CONFIG_BLK_DEV_INITRD` | `n` (`is not set`) | Disables `initrd`/`initramfs` support. The kernel mounts the root filesystem directly (`root=/dev/mmcblk0p2 rw rootwait`), saving RAM and decompression time at boot. |
| `CONFIG_SWAP` | `y` | Enables paging (swap) in the kernel. |
| `CONFIG_ZRAM` | `m` | Module for a compressed block RAM disk (used as swap in RAM). |
| `CONFIG_ZRAM_BACKEND_FORCE_LZO`, `CONFIG_ZRAM_BACKEND_LZO` | `y` | Enables the LZO compression backend for `zram`. |
| `CONFIG_ZRAM_DEF_COMP_LZORLE`, `CONFIG_ZRAM_DEF_COMP` | `y`, `"lzo-rle"` | Sets the default `zram` compression algorithm to the fast `lzo-rle` (`CONFIG_CRYPTO_LZO=m`, `CONFIG_LZO_COMPRESS=m`, `CONFIG_LZO_DECOMPRESS=m`). |
| `CONFIG_DEBUG_INFO_NONE` | `y` | Disables generation of DWARF debug information in the kernel image. |
| `CONFIG_KALLSYMS` | `n` (`is not set`) | Removes the kernel symbol table from RAM (saves static memory). |
| `CONFIG_DEBUG_DRIVER`, `CONFIG_DEBUG_VM`, `CONFIG_DEBUG_VFS`, `CONFIG_DEBUG_SPINLOCK`, `CONFIG_DEBUG_MUTEXES`, `CONFIG_DEBUG_KMEMLEAK`, `CONFIG_DEBUG_LL` | `n` (`is not set`) | Disables debugging checks and tracing in the production kernel (only the basic `CONFIG_PRINTK=y` is kept). |
| `CONFIG_EXT4_FS` | `y` | Built-in support for the EXT4 root filesystem (`CONFIG_EXT4_FS_POSIX_ACL=y`). |
| `CONFIG_XFS_FS`, `CONFIG_BTRFS_FS`, `CONFIG_F2FS_FS`, `CONFIG_OVERLAY_FS`, `CONFIG_SQUASHFS`, `CONFIG_NFS_FS`, `CONFIG_CIFS` | `n` (`is not set`) | Disables unused filesystems. |
| `CONFIG_MEDIA_SUPPORT` | `n` (`is not set`) | Disables the multimedia subsystem (V4L2 etc.). |
| `CONFIG_CC_OPTIMIZE_FOR_SIZE`, `CONFIG_LD_DEAD_CODE_DATA_ELIMINATION`, `CONFIG_TRIM_UNUSED_KSYMS` | `y` | Smaller code and removal of unused functions. Out-of-tree modules must therefore be compiled together with the kernel. |
| `CONFIG_CMA_SIZE_MBYTES` | `4` | Reserve for DMA (previously 16 MB). |
| `CONFIG_IPV6`, `CONFIG_NETFILTER`, `CONFIG_IO_URING`, `CONFIG_DEBUG_FS`, `CONFIG_IKCONFIG`, `CONFIG_COREDUMP`, `CONFIG_SND_SOC`, `CONFIG_HWMON` | `n` (`is not set`) | Nothing in the system uses them. |
| `CONFIG_BRIDGE`, `CONFIG_PHYLIB` | `m` | Loaded only when needed. |
| `CONFIG_DRM_ST7586` | `y` | Built-in driver for the monochrome EV3 LCD display (the specific `TINYDRM_*` and `DRM_PANEL_*` drivers are disabled; `CONFIG_DRM_FBDEV_EMULATION=y`). |

### 1.2 LEGO drivers, connectivity and built-in firmware

* **LEGO EV3 subsystem**: built directly into the kernel (`CONFIG_LEGO_DRIVERS=y`, `CONFIG_LEGOEV3_DRIVERS=y`, `CONFIG_LEGOEV3_PORTS=y`, `CONFIG_LEGOEV3_PRU=y`, `CONFIG_LEGOEV3_SOUND=y`, `CONFIG_LEGOEV3_MOTORS=y`, `CONFIG_LEGO_PORTS=y`, `CONFIG_LEGO_SENSORS=y`, `CONFIG_EV3_ANALOG_SENSORS=y`, `CONFIG_EV3_UART_SENSORS=y`, `CONFIG_LEGO_TACHO_MOTORS=y`, `CONFIG_LEGO_SERVO_MOTORS=y`, `CONFIG_LEGO_DC_MOTORS=y`).
* **Bluetooth via serdev**: `CONFIG_SERIAL_DEV_BUS=y`, `CONFIG_SERIAL_DEV_CTRL_TTYPORT=y`, `CONFIG_BT_HCIUART=y`, `CONFIG_BT_HCIUART_SERDEV=y`, `CONFIG_BT_HCIUART_H4=y`, `CONFIG_BT_HCIUART_LL=y` (TI HCILL protocol for the CC2560).
* **USB MUSB**: `CONFIG_USB_MUSB_HDRC=y`, `CONFIG_USB_MUSB_DUAL_ROLE=y`, `CONFIG_USB_MUSB_DA8XX=y`.
* **Built-in firmware (`CONFIG_FW_LOADER=y`)**:
  ```text
  CONFIG_EXTRA_FIRMWARE="ti-connectivity/TIInit_6.2.31.bts regulatory.db regulatory.db.p7s ev3-pru1.fw PRU_SUART.bin"
  CONFIG_EXTRA_FIRMWARE_DIR="firmware"
  ```

### 1.3 Resulting kernel image (`uImage`)

The `build.sh` script (`build_kernel()`) compiles `zImage`, `da850-lego-ev3.dtb` and the modules, appends the DTB to the end of `zImage` (`zImage.dtb`) and wraps them in a U-Boot header using `mkimage`:

```bash
mkimage -A arm -O linux -T kernel -C none \
        -a 0xc0008000 -e 0xc0008000 \
        -n "Linux-7.3.1-BRICKED" \
        -d zImage.dtb build/uImage
```

---

## 2. Device Tree (`kernel/linux-7.3.1/arch/arm/boot/dts/ti/davinci/da850-lego-ev3.dts`)

The root node defines `compatible = "lego,ev3", "ti,da850"`, `model = "LEGO MINDSTORMS EV3"`, the boot parameters `console=tty0 root=/dev/mmcblk0p2 rw rootwait panic=10`, memory `memory@c0000000` (`64 MiB`) and the CPU `arm,arm926ej-s` with the active operating point `opp120-375000000` (375 MHz).

### 2.1 UART and the TI CC2560 Bluetooth chip (`serial2`)

The aliases in the DTS map the SoC serial ports as follows:
* `serial0` -> `/soc@1c00000/serial@42000` (`ttyS0`, input port `in2`)
* `serial1` -> `/soc@1c00000/serial@10c000` (`ttyS1`, input port `in1`)
* `serial2` -> `/soc@1c00000/serial@10d000` (Bluetooth CC2560)

The `serial@10d000` node (`ti,da830-uart`, `ns16550a`) has `auto-flow-control` enabled and the pinctrl groups `serial2-rxtx-pins`, `serial2-rtscts-pins` and `bt-pic-bias-groups`. Its child `serdev` node `bluetooth` configures the CC2560 chip:

* `compatible = "ti,cc2560"`
* `clocks` / `clock-names = "ext_clock"`: refers to the `bt-clock` node (`compatible = "pwm-clock"`, `clock-frequency = <0x8000>` = **32 768 Hz**), which is generated by the timer `pwm@308000` (`ti,da850-ecap`, period `0x7736` ns) through pinctrl `ecap2-pins`.
* `enable-gpios`: GPIO for enabling the Bluetooth chip.
* `max-speed = <0x1e8480>`: maximum transfer rate **2 000 000 Bd** (2 Mbps).
* `nvmem-cells` / `nvmem-cell-names = "bd-address"`: reads the Bluetooth MAC address directly from the I2C EEPROM (`eeprom@50`, offset `bdaddr@3f06`, length 6 B).

### 2.2 USB controller (`usb@200000`)

The micro-USB port of the EV3 brick is controlled by the `usb@200000` node (`compatible = "ti,da830-musb"`):
* `dr_mode = "peripheral"` — the port is permanently set to USB device (gadget) mode.
* `phys = <0x24 0x00>` (`usb-phy`) and the child DMA controller `dma-controller@201000` (`compatible = "ti,da830-cppi41"`, 4 channels `rx1`–`rx4` and `tx1`–`tx4`).
* The host USB-A port is separate in the `usb@225000` node (`ti,da830-ohci`) with `vbus-supply` from the `vcc5v` regulator.

### 2.3 ST7586 display over SPI (`spi@30e000`)

The EV3 brick LCD display (178×128 px) is connected to the `spi@30e000` bus (`compatible = "ti,da830-spi"`) with pinctrl `pinmux_lcd` and `cs-gpios`:
* Child node `display@0`:
  * `compatible = "lego,ev3-lcd"`
  * `spi-max-frequency = <0x989680>` (10 MHz)
  * `a0-gpios` (command/data switching) and `reset-gpios`

### 2.4 PRU and shared memory

* `remote-processor@30000` (`compatible = "ev3dev,da850-pruss"`):
  * `intc` (`ev3dev,da850-pru-intc`): PRU interrupt controller.
  * `pru0` (`ev3dev,da850-pru-rproc`): has `status = "disabled"`, because PRU0 is directly driven by the Soft-UART driver `serial@30000` (`compatible = "ev3dev,omapl-pru-suart"`, `PRU_SUART.bin`).
  * `pru1` (`ev3dev,da850-pru-rproc`): loads `firmware = "ev3-pru1.fw"` and exposes the child node `ev3-tacho-rpmsg@0` (`compatible = "ev3dev,ev3-pru-tacho"`, including 4 `pwm-gpios` for the LEDs) through `virtio,rpmsg`. The PRU reads the motor positions, controls the LED brightness and corrects the motor power 1000 times per second, see 2.5.
* `reserved-memory/serial@80000000`: reserved 8 KiB (`0x2000` B, `no-map`) in L3 shared RAM for the PRU0 Soft-UART.

### 2.5 Who controls the motors

The chip has two PRUs, small processors with precise timing. PRU0 handles the serial line for sensor ports 3 and 4. PRU1 takes care of the motors and the LEDs.

| Who | What | How often |
| :--- | :--- | :--- |
| Linux (`tacho_motor_regulator.c`) | motion planning: where the motor should be, how fast and how much power that needs | 100× per second |
| Linux (`ev3_ports_out.c`) | direction of rotation (GPIO) | on change |
| PRU1 (`ev3_pru_motor.h`) | encoders | about every 10 µs |
| PRU1 | power correction according to the actual position and speed, write to the PWM | 1000× per second |

* **Why not everything in the PRU:** the PRU program is only 4 kB, it cannot multiply, and the motor direction is in a register shared with other pins. Only Linux may change it; otherwise they would overwrite each other's changes.
* **Linux cannot keep up:** the PRU continues according to the last plan. After 100 ms without a command, the motor stops.
* **The PRU does not respond or has old firmware:** Linux controls the motors on its own as before; `dmesg` has a message about it.
* **Disabling:** `echo 0 > /sys/module/ev3_pru_motors/parameters/enabled`, `echo 1` enables it again.
* The structures in shared memory are in `ev3_pru_motor.h`. The file must be the same in the firmware and in the drivers; `scripts/test_tools.sh` checks it.
* `test/pru.c` executes the compiled firmware on a computer instruction by instruction, with a model of four motors.

### 2.6 Input and output ports (`ev3-ports`)

The `ev3-ports` node (`compatible = "ev3dev,ev3-ports"`) defines 4 input and 4 output ports:

* **Input ports (`in1`–`in4`, `ev3dev,ev3-input-port`)**:
  Each port has three pinctrl states (`"default"`, `"i2c"`, `"uart"`), two ADC channels from `adc@3` (`ti,ads7957`) for `pin1` and `pin6`, GPIO pins (`pin1`, `pin2`, `pin5`, `pin6`, `buf-ena`), the I2C clock (`i2c-clk`), the I2C adapter number and the TTY name for UART sensors:

  | Port | `ev3dev,tty-name` | `ev3dev,i2c-adapter` | UART controller |
  | :--- | :--- | :--- | :--- |
  | `in1` | `ttyS1` | `3` | SoC `serial@10c000` |
  | `in2` | `ttyS0` | `4` | SoC `serial@42000` |
  | `in3` | `ttySU1` | `5` | PRU0 Soft-UART (`serial@30000`) |
  | `in4` | `ttySU0` | `6` | PRU0 Soft-UART (`serial@30000`) |

* **Output ports (`outA`–`outD`, `ev3dev,ev3-output-port`)**:
  They contain the ADC channel `pin5` (`ti,ads7957`), GPIO for pin detection and control (`pin1`, `pin2`, `pin5-det`, `pin5`, `pin6`), hardware PWM outputs (`pwm@302000` for `outA`/`outB`, `pwm@306000` for `outC`, `pwm@307000` for `outD`) and a `motor` child node connected to the IIO channels `"count"` and `"rate"` from `ev3-tacho-rpmsg@0`.

---

## 3. LEGO EV3 drivers and kernel fixes

### 3.1 Sensor autodetection state machine (`drivers/lego-linux-drivers/ev3/ev3_ports_in.c`)

In `auto` mode (`EV3_INPUT_PORT_MODE_AUTO`), each input port is watched by one `delayed_work` (`ev3_input_port_poll_work`). When something changes, it runs every **20 ms**; when idle, every **50 ms**. It registers and unregisters devices directly, without other helper tasks:

* `SETTLE_CNT = 1` (20 ms) — settling time after switching the port pins to the floating state.
* `ADD_CNT = 18` (360 ms) — time of stable pin state required to confirm a sensor connection.
* `REMOVE_CNT = 5` (100 ms) — time to confirm a sensor disconnection.

States of the state machine (`enum connection_state`):
1. **`CON_STATE_INIT`**: If no sensor is registered, it puts the pins into the floating state (`ev3_input_port_float()`), sets `SENSOR_NONE` and moves to `CON_STATE_INIT_SETTLE`.
2. **`CON_STATE_INIT_SETTLE`**: Waits 20 ms (`SETTLE_CNT`) and moves to `CON_STATE_NO_DEV`.
3. **`CON_STATE_NO_DEV`**: Evaluates the flags `pin_state_flags` (`PIN_STATE_FLAG_PIN2_LOW`, `PIN_STATE_FLAG_PIN1_LOADED` when `pin1_mv < 4900 mV`, `PIN_STATE_FLAG_PIN5_LOW`, `PIN_STATE_FLAG_PIN6_HIGH`). As soon as they stay unchanged for `ADD_CNT` (360 ms), it decides the sensor type:
   * **Pin 2 is at logic 0 (`PIN2_LOW`)** -> NXT sensor (`CON_STATE_HAVE_NXT`): distinguishes `SENSOR_NXT_COLOR`, `SENSOR_NXT_I2C`, `SENSOR_NXT_ANALOG` (including `SENSOR_TYPE_ID_NXT_LIGHT` / `NXT_TOUCH`). If the voltage on pin 1 is in the band `850–950 mV` (`PIN1_TOUCH_LOW`–`PIN1_TOUCH_HIGH`), it moves to **`CON_STATE_TEST_NXT_TOUCH`**, where after 20 ms it checks the stability of the voltage within tolerance `±10 mV` (`PIN1_TOUCH_VAR`).
   * **Pin 1 is loaded (`PIN1_LOADED`)** -> EV3 sensor (`CON_STATE_HAVE_EV3`):
     * `pin1_mv > 3100 mV` (`PIN1_NEAR_PIN2`) -> `SENSOR_ERR` (a motor shorting pin 1 and pin 2 was detected).
     * `pin1_mv < 100 mV` (`PIN1_NEAR_GND`) -> **`SENSOR_EV3_UART`** (digital EV3 UART sensor).
     * Otherwise **`SENSOR_EV3_ANALOG`** -> the function `to_ev3_analog_sensor_type_id()` compares the ID resistor voltage with 14 defined bands (`PIN1_ID_01` = 206 mV to `PIN1_ID_14` = 2826 mV, tolerance `PIN1_ID_VAR` = ±50 mV; for example `PIN1_ID_02` = 417 mV corresponds to `LEGO_EV3_TOUCH_SENSOR_NAME`).
   * **Pin 6 is at logic 1 (`PIN6_HIGH`)** -> `CON_STATE_HAVE_I2C` (`SENSOR_NXT_I2C` for third-party sensors without pin 2 grounded).
   * **Only pin 5 at logic 0** -> `CON_STATE_HAVE_PIN5_ERR` (`SENSOR_ERR`).
4. **Disconnection monitoring (`CON_STATE_HAVE_NXT`, `CON_STATE_HAVE_EV3`, `CON_STATE_HAVE_I2C`, `CON_STATE_HAVE_PIN5_ERR`)**: If the connection condition disappears for `REMOVE_CNT` (100 ms), `ev3_input_port_unregister_sensor` is called and the state machine returns to `CON_STATE_INIT`.

When `sensor_type` changes, the state machine sends a `KOBJ_CHANGE` uevent.

**I2C sensors from NXT** are handled by `ev3/ev3_i2c.c`, which creates the bus in software on the port wires (clock pin 5, data pin 6, about 9600 Hz). LEGO sensors do not understand a repeated start, so a stop and one extra clock pulse are sent between the write and the read. After connection, `nxt_i2c_sensor_scan()` goes through the known addresses; the normal kernel search cannot be used because the ultrasonic sensor has address 0x01, which the kernel rejects. Sensors that do not identify themselves are connected in the `other-i2c` port mode by writing to `/sys/bus/i2c/devices/i2c-<number>/new_device`.

The system detects the NXT 2.0 color sensor (`nxt-color`), but there is no driver for it.

### 3.1.1 Driver tests in the emulator (`drivers/lego-linux-drivers/test`)

`run-qemu.sh` starts the kernel in QEMU (`versatilepb`, the same ARM926EJ-S processor, 64 MB RAM) with a simulated motor, sensors, ADC and speaker (`ev3_mock.c`, `CONFIG_LEGOEV3_MOCK`). The simulated module must not be in the kernel for the brick.

| Test | What it tests |
| :--- | :--- |
| `touch`, `hotplug`, `set_device`, `modes` | touch sensor, connecting and disconnecting, port modes |
| `motor`, `motor_stress`, `kinds_motor` | large and medium motor, NXT motors and Actuonix L12 |
| `kinds_analog` | analog sensors from NXT and other manufacturers, recognizing EV3 sensors by resistance |
| `kinds_i2c` | all 30 I2C sensors in all modes; the simulated sensor reads individual bits on the wires |
| `uart`, `kinds_uart` | EV3 color, ultrasonic, gyroscopic and infrared sensor and an unknown UART sensor |
| `battery`, `sound`, `idle` | battery, sound, idle load |

The names are written one after another, separated by commas; without them, all are run. The simulation tests the drivers, not the electronics: the display, buttons, LEDs, PRU firmware and real bus timing can only be verified on the brick.

### 3.2 UART Line Discipline daemon (`system/ev3-uart-ld.c`)

When `ev3_ports_in.c` detects `SENSOR_EV3_UART`, it switches the pinctrl of the port to the `"uart"` state, enables `buf_ena_gpio` and registers the dummy device `ev3-uart-host`. The EV3 UART sensor protocol itself is provided in the kernel by the **`N_LEGOEV3` (number 29)** line discipline from the module `drivers/lego-linux-drivers/sensors/ev3_uart_sensor_ld.c`.

Because the minimal BusyBox userspace does not use a full-featured `udev` with `ldattach`, it is replaced by the native C daemon `ev3-uart-ld` (`system/ev3-uart-ld.c`):
* It watches the mapping of all 4 input ports:
  * `in1` -> `/dev/ttyS1`
  * `in2` -> `/dev/ttyS0`
  * `in3` -> `/dev/ttySU1`
  * `in4` -> `/dev/ttySU0`
* Every **300 ms** (`usleep(300000)`) it scans `/sys/class/lego-port/*` and checks the files `address`, `driver_name` (`"ev3-uart-host"`) and `status` (`"ev3-uart"`).
* As soon as it detects a UART sensor and the port does not yet have an open descriptor, it opens the corresponding TTY (`O_RDWR | O_NOCTTY | O_NONBLOCK`) and calls `ioctl(fd, TIOCSETD, &ldisc)` with `N_LEGOEV3` (`29`).
* After the sensor is disconnected, it switches the discipline back to `N_TTY` and closes the descriptor. It logs events to `stdout` and to `/media/bootfs/uart_ld.log`.

### 3.3 UDC state fix on suspend/resume (`kernel/linux-7.3.1/drivers/usb/musb/musb_gadget.c`)

In the USB MUSB gadget driver, the management of the USB device state (`musb->g.state`) was fixed in `musb_gadget.c` for the transition of the bus into power-saving mode and for its wake-up:

* In `musb_g_suspend()`, in the `OTG_STATE_B_PERIPHERAL` state, `musb->is_suspended = 1` is set and the gadget state is changed by calling `usb_gadget_set_state(&musb->g, USB_STATE_SUSPENDED)`.
* In `musb_g_resume()`, when returning from suspend in the `OTG_STATE_B_WAIT_ACON` and `OTG_STATE_B_PERIPHERAL` states, the previous state is checked and if `musb->g.state == USB_STATE_SUSPENDED`, the gadget state is restored with `usb_gadget_set_state(&musb->g, USB_STATE_CONFIGURED)` before calling `musb->gadget_driver->resume(&musb->g)`.

This fix ensures that the UDC interface in sysfs correctly reports the active `configured` state after USB communication with the host PC wakes up.

---

## 4. PRU firmware (`firmware/pru-firmware/ev3-pru1`)

The PRU1 coprocessor in the AM1808 SoC reads the quadrature encoders of all 4 motors (`A`–`D`) in real time, generates the PWM for the 4 status LEDs of the EV3 brick, and regulates the motor power 1000 times per second.

### 4.1 Building with TI PRU CGT (`clpru`)

The Makefile in `firmware/pru-firmware/ev3-pru1/Makefile` uses the **TI PRU Code Generation Tools** (`PRU_CGT ?= /usr/share/ti/cgt-pru`, compiler `clpru`, archiver `arpru`):
* First it builds the library `rpmsg_lib.lib` from `../pru-software-support-package/lib/src/rpmsg_lib`.
* It compiles `main.c` with the flags `-v1 -O2 -DAM18XX --endian=little --hardware_mac=off` and links it with the linker script `AM18xx_PRU.cmd` (`--stack_size=0x100 --heap_size=0x100`) into the resulting ELF firmware `firmware/pru-firmware/ev3-pru1/gen/ev3-pru1.fw`.

### 4.2 Architecture and functions (`main.c`, `resource_table.h`)

* **RPMsg communication**: `resource_table.h` defines a `custom_resource_table` in the `.resource_table` section with two vrings (`vring0`, `vring1`, size 16). After startup the firmware waits for the `VIRTIO_CONFIG_S_DRIVER_OK` flag from Linux and registers the RPMsg channel `"ev3-tacho-rpmsg"` (interrupts `EVENT_FROM_ARM = 61`, `EVENT_TO_ARM = 60`, `HOST_INT = 1 << 31`).
* **Shared memory (`0x80002000`)**: The `ev3_pru_tacho_remote_data` structure is mapped at `REMOTE_DATA_ADDR = 0x80002000` (8 KiB past the start of the 128 KiB shared RAM, because the first 8 KiB `0x80000000`–`0x80001FFF` are used by the PRU0 Soft-UART). It contains the ring buffers `position[4][256]`, `timestamp[4][256]`, the `head[4]` pointers and the `pwm[4]` array. Linux requests the `REMOTE_DATA_ADDR` address with the message `EV3_PRU_TACHO_MSG_DATA_ADDR`. The motor commands and state (`struct ev3_pru_motors`) follow after it at offset `EV3_PRU_MOTORS_OFFSET` (`0x2400`).
* **Tachometers and LED PWM**: In the main loop PRU1 reads the 24 MHz timer `TIMER64P0.TIM34`, evaluates the quadrature states `INTx`/`DIRx` for `EV3_PRU_TACHO_A`–`D` (writes to the ring buffer when the position changes or after 50 ms) and updates the software PWM for the 4 LEDs (`GPIO 6[13]`, `6[7]`, `6[14]`, `6[12]`) at a frequency of **~366 Hz** (`24 MHz / 256 / 256`).
* **Motor power regulation**: The main loop also calls `update_motor()` for one motor at a time (rotating through `A`–`D`, so that no encoder step is missed). It takes the new commands from Linux (`ev3_pru_motor_take()`, guarded by the command sequence number), advances the reference position by `step` every 1 ms (`EV3_PRU_MOTOR_TICK = 24000` timer ticks) and computes the power correction from the actual position and speed (`ev3_pru_motor_step()`). It writes the result to the PWM compare registers in `set_motor_power()` (eHRPWM1 for motors A/B, eCAP for C/D). The direction itself remains under the control of Linux. After `EV3_PRU_MOTOR_TIMEOUT` (100 ms) without a new command, the motor stops.

### 4.3 Installation and embedding into the kernel

The `build_firmware()` function in `build.sh`, after building the firmware (or from the backup prebuilt file in `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw` if `clpru` is not installed), copies `ev3-pru1.fw` to two places:
1. **`rootfs_overlay/lib/firmware/ev3-pru1.fw`** -> available in the target filesystem as `/lib/firmware/ev3-pru1.fw`.
2. **`kernel/linux-7.3.1/firmware/ev3-pru1.fw`** -> thanks to the `CONFIG_EXTRA_FIRMWARE` option, the firmware is built directly into the kernel image (`uImage`), so `ev3dev,da850-pru-rproc` can load it immediately at kernel startup, before the rootfs is mounted.

