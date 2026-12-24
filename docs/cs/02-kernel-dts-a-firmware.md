# Jádro Linux 7.3.1, Device Tree, ovladače EV3 a PRU firmware

Tento dokument popisuje nízkoúrovňovou vrstvu systému **EV3 Clean OS (BRICKED)**: konfiguraci jádra Linux `7.3.1` optimalizovanou pro 64 MiB RAM, popis hardwaru v Device Tree (`da850-lego-ev3.dts`), specifické ovladače a opravy pro LEGO MINDSTORMS EV3 a sestavení firmwaru pro koprocesor PRU1.

---

## 1. Konfigurace jádra Linux 7.3.1 (`kernel/linux-7.3.1/.config`)

Procesor TI AM1808 / DA850 (`arm926ej-s`) na kostce EV3 disponuje pouze **64 MiB operační paměti** (`0x4000000` B od adresy `0xc0000000`). Konfigurace jádra proto minimalizuje statickou spotřebu RAM i velikost výsledného obrazu.

### 1.1 Optimalizace paměti a velikosti obrazu

| Konfigurační volba | Hodnota | Účel a dopad |
| :--- | :--- | :--- |
| `CONFIG_BLK_DEV_INITRD` | `n` (`is not set`) | Vypíná podporu `initrd`/`initramfs`. Jádro připojuje kořenový souborový systém přímo (`root=/dev/mmcblk0p2 rw rootwait`), čímž šetří RAM i čas dekomprese při startu. |
| `CONFIG_SWAP` | `y` | Povoluje stránkování (swap) v jádře. |
| `CONFIG_ZRAM` | `m` | Modul pro komprimovaný blokový RAM disk (používá se jako swap v RAM). |
| `CONFIG_ZRAM_BACKEND_FORCE_LZO`, `CONFIG_ZRAM_BACKEND_LZO` | `y` | Povoluje LZO kompresní backend pro `zram`. |
| `CONFIG_ZRAM_DEF_COMP_LZORLE`, `CONFIG_ZRAM_DEF_COMP` | `y`, `"lzo-rle"` | Nastavuje výchozí kompresní algoritmus `zram` na rychlý `lzo-rle` (`CONFIG_CRYPTO_LZO=m`, `CONFIG_LZO_COMPRESS=m`, `CONFIG_LZO_DECOMPRESS=m`). |
| `CONFIG_DEBUG_INFO_NONE` | `y` | Vypíná generování DWARF ladicích informací do obrazu jádra. |
| `CONFIG_KALLSYMS` | `n` (`is not set`) | Odstraňuje tabulku symbolů jádra z RAM (úspora statické paměti). |
| `CONFIG_DEBUG_DRIVER`, `CONFIG_DEBUG_VM`, `CONFIG_DEBUG_VFS`, `CONFIG_DEBUG_SPINLOCK`, `CONFIG_DEBUG_MUTEXES`, `CONFIG_DEBUG_KMEMLEAK`, `CONFIG_DEBUG_LL` | `n` (`is not set`) | Vypíná ladicí kontroly a trasování v produkčním jádře (ponecháno pouze základní `CONFIG_PRINTK=y`). |
| `CONFIG_EXT4_FS` | `y` | Vestavěná podpora kořenového souborového systému EXT4 (`CONFIG_EXT4_FS_POSIX_ACL=y`). |
| `CONFIG_XFS_FS`, `CONFIG_BTRFS_FS`, `CONFIG_F2FS_FS`, `CONFIG_OVERLAY_FS`, `CONFIG_SQUASHFS`, `CONFIG_NFS_FS`, `CONFIG_CIFS` | `n` (`is not set`) | Vypíná nepoužívané souborové systémy. |
| `CONFIG_MEDIA_SUPPORT` | `n` (`is not set`) | Vypíná multimediální subsystém (V4L2 apod.). |
| `CONFIG_CC_OPTIMIZE_FOR_SIZE`, `CONFIG_LD_DEAD_CODE_DATA_ELIMINATION`, `CONFIG_TRIM_UNUSED_KSYMS` | `y` | Menší kód a vyřazení nepoužitých funkcí. Moduly mimo strom jádra se proto musí překládat spolu s ním. |
| `CONFIG_CMA_SIZE_MBYTES` | `4` | Rezerva pro DMA (dříve 16 MB). |
| `CONFIG_IPV6`, `CONFIG_NETFILTER`, `CONFIG_IO_URING`, `CONFIG_DEBUG_FS`, `CONFIG_IKCONFIG`, `CONFIG_COREDUMP`, `CONFIG_SND_SOC`, `CONFIG_HWMON` | `n` (`is not set`) | Nic v systému je nepoužívá. |
| `CONFIG_BRIDGE`, `CONFIG_PHYLIB` | `m` | Načtou se, jen když jsou potřeba. |
| `CONFIG_DRM_ST7586` | `y` | Vestavěný ovladač pro monochromatický LCD displej EV3 (ostatní `TINYDRM_*` a `DRM_PANEL_*` jsou vypnuty kromě `CONFIG_DRM_PANEL_SIMPLE=m` a `CONFIG_DRM_FBDEV_EMULATION=y`). |

### 1.2 LEGO ovladače, konektivita a vestavěný firmware

* **LEGO EV3 subsystém**: vestavěn přímo do jádra (`CONFIG_LEGO_DRIVERS=y`, `CONFIG_LEGOEV3_DRIVERS=y`, `CONFIG_LEGOEV3_PORTS=y`, `CONFIG_LEGOEV3_PRU=y`, `CONFIG_LEGOEV3_SOUND=y`, `CONFIG_LEGOEV3_MOTORS=y`, `CONFIG_LEGO_PORTS=y`, `CONFIG_LEGO_SENSORS=y`, `CONFIG_EV3_ANALOG_SENSORS=y`, `CONFIG_EV3_UART_SENSORS=y`, `CONFIG_LEGO_TACHO_MOTORS=y`, `CONFIG_LEGO_SERVO_MOTORS=y`, `CONFIG_LEGO_DC_MOTORS=y`).
* **Bluetooth přes serdev**: `CONFIG_SERIAL_DEV_BUS=y`, `CONFIG_SERIAL_DEV_CTRL_TTYPORT=y`, `CONFIG_BT_HCIUART=y`, `CONFIG_BT_HCIUART_SERDEV=y`, `CONFIG_BT_HCIUART_H4=y`, `CONFIG_BT_HCIUART_LL=y` (protokol TI HCILL pro CC2560).
* **USB MUSB**: `CONFIG_USB_MUSB_HDRC=y`, `CONFIG_USB_MUSB_DUAL_ROLE=y`, `CONFIG_USB_MUSB_DA8XX=y`.
* **Vestavěný firmware (`CONFIG_FW_LOADER=y`)**:
  ```text
  CONFIG_EXTRA_FIRMWARE="ti-connectivity/TIInit_6.2.31.bts regulatory.db regulatory.db.p7s ev3-pru1.fw PRU_SUART.bin"
  CONFIG_EXTRA_FIRMWARE_DIR="firmware"
  ```

### 1.3 Výsledný obraz jádra (`uImage`)

Skript `build.sh` (`build_kernel()`) přeloží `zImage`, `da850-lego-ev3.dtb` a moduly, připojí DTB na konec `zImage` (`zImage.dtb`) a obalí je hlavičkou U-Boot pomocí `mkimage`:

```bash
mkimage -A arm -O linux -T kernel -C none \
        -a 0xc0008000 -e 0xc0008000 \
        -n "Linux-7.3.1-BRICKED" \
        -d zImage.dtb build/uImage
```

* `kernel/linux-7.3.1/arch/arm/boot/zImage`: **3 238 312 B** (~3,09 MiB)
* `build/uImage`: **3 266 492 B** (~3,12 MiB), před zmenšením 5,1 MB

---

## 2. Device Tree (`kernel/linux-7.3.1/arch/arm/boot/dts/ti/davinci/da850-lego-ev3.dts`)

Kořenový uzel definuje `compatible = "lego,ev3", "ti,da850"`, `model = "LEGO MINDSTORMS EV3"`, bootovací parametry `console=tty0 root=/dev/mmcblk0p2 rw rootwait panic=10`, paměť `memory@c0000000` (`64 MiB`) a CPU `arm,arm926ej-s` s aktivním pracovním bodem `opp120-375000000` (375 MHz).

### 2.1 UART a Bluetooth čip TI CC2560 (`serial2`)

Aliasy v DTS mapují sériové porty SoC následovně:
* `serial0` -> `/soc@1c00000/serial@42000` (`ttyS0`, vstupní port `in2`)
* `serial1` -> `/soc@1c00000/serial@10c000` (`ttyS1`, vstupní port `in1`)
* `serial2` -> `/soc@1c00000/serial@10d000` (Bluetooth CC2560)

Uzel `serial@10d000` (`ti,da830-uart`, `ns16550a`) má zapnuté `auto-flow-control` a pinctrl skupiny `serial2-rxtx-pins`, `serial2-rtscts-pins` a `bt-pic-bias-groups`. Jeho podřízený `serdev` uzel `bluetooth` konfiguruje čip CC2560:

* `compatible = "ti,cc2560"`
* `clocks` / `clock-names = "ext_clock"`: odkazuje na uzel `bt-clock` (`compatible = "pwm-clock"`, `clock-frequency = <0x8000>` = **32 768 Hz**), který je generován časovačem `pwm@308000` (`ti,da850-ecap`, perioda `0x7736` ns) přes pinctrl `ecap2-pins`.
* `enable-gpios`: GPIO pro povolení Bluetooth čipu.
* `max-speed = <0x1e8480>`: maximální přenosová rychlost **2 000 000 Bd** (2 Mbps).
* `nvmem-cells` / `nvmem-cell-names = "bd-address"`: čte MAC adresu Bluetooth přímo z I2C EEPROM (`eeprom@50`, offset `bdaddr@3f06`, délka 6 B).

### 2.2 USB řadič (`usb@200000`)

Micro-USB port kostky EV3 je řízen uzlem `usb@200000` (`compatible = "ti,da830-musb"`):
* `dr_mode = "peripheral"` — port je pevně nastaven do režimu USB zařízení (gadget).
* `phys = <0x24 0x00>` (`usb-phy`) a podřízený DMA řadič `dma-controller@201000` (`compatible = "ti,da830-cppi41"`, 4 kanály `rx1`–`rx4` a `tx1`–`tx4`).
* Hostitelský USB-A port je oddělen v uzlu `usb@225000` (`ti,da830-ohci`) s napájením `vbus-supply` z regulátoru `vcc5v`.

### 2.3 Displej ST7586 přes SPI (`spi@30e000`)

LCD displej kostky EV3 (178×128 px) je připojen na sběrnici `spi@30e000` (`compatible = "ti,da830-spi"`) s pinctrl `pinmux_lcd` a `cs-gpios`:
* Poduzel `display@0`:
  * `compatible = "lego,ev3-lcd"`
  * `spi-max-frequency = <0x989680>` (10 MHz)
  * `a0-gpios` (přepínání příkaz/data) a `reset-gpios`

### 2.4 PRU a sdílená paměť

* `remote-processor@30000` (`compatible = "ev3dev,da850-pruss"`):
  * `intc` (`ev3dev,da850-pru-intc`): řadič přerušení PRU.
  * `pru0` (`ev3dev,da850-pru-rproc`): má `status = "disabled"`, protože jádro PRU0 je přímo obsluhováno ovladačem Soft-UART `serial@30000` (`compatible = "ev3dev,omapl-pru-suart"`, `PRU_SUART.bin`).
  * `pru1` (`ev3dev,da850-pru-rproc`): načítá `firmware = "ev3-pru1.fw"` a přes `virtio,rpmsg` vystavuje poduzly `ev3-tacho-rpmsg@0` (`compatible = "ev3dev,ev3-pru-tacho"`, včetně 4 `pwm-gpios` pro LED). PRU čte polohu motorů, řídí jas LED a 1000× za sekundu opravuje jejich výkon, viz 2.5.
* `reserved-memory/serial@80000000`: vyhrazených 8 KiB (`0x2000` B, `no-map`) v L3 sdílené RAM pro PRU0 Soft-UART.

### 2.5 Kdo řídí motory

Čip má dvě PRU, malé procesory s přesným časem. PRU0 dělá sériovou linku pro senzorové porty 3 a 4. PRU1 se stará o motory a LED.

| Kdo | Co | Jak často |
| :--- | :--- | :--- |
| Linux (`tacho_motor_regulator.c`) | plán pohybu: kde má motor být, jak rychle a jaká síla je na to potřeba | 100× za sekundu |
| Linux (`ev3_ports_out.c`) | směr otáčení (GPIO) | při změně |
| PRU1 (`ev3_pru_motor.h`) | enkodéry | asi každých 10 µs |
| PRU1 | oprava síly podle skutečné polohy a rychlosti, zápis do PWM | 1000× za sekundu |

* **Proč ne všechno v PRU:** program PRU má jen 4 kB, neumí násobit a směr motoru je v registru společném s jinými piny. Ten smí měnit jen Linux, jinak by si změny navzájem přepisovali.
* **Linux nestíhá:** PRU pokračuje podle posledního plánu. Po 100 ms bez příkazu motor zastaví.
* **PRU neodpovídá nebo má starý firmware:** motory řídí Linux sám jako dřív, v `dmesg` je o tom zpráva.
* **Vypnutí:** `echo 0 > /sys/module/ev3_pru_motors/parameters/enabled`, `echo 1` ho zase zapne.
* Struktury ve sdílené paměti jsou v `ev3_pru_motor.h`. Soubor musí být stejný ve firmwaru i v ovladačích, kontroluje to `scripts/test_tools.sh`.
* `test/pru.c` vykonává přeložený firmware na počítači instrukci po instrukci s modelem čtyř motorů.

### 2.5 Vstupní a výstupní porty (`ev3-ports`)

Uzel `ev3-ports` (`compatible = "ev3dev,ev3-ports"`) definuje 4 vstupní a 4 výstupní porty:

* **Vstupní porty (`in1`–`in4`, `ev3dev,ev3-input-port`)**:
  Každý port má tři pinctrl stavy (`"default"`, `"i2c"`, `"uart"`), dva ADC kanály z `adc@3` (`ti,ads7957`) pro `pin1` a `pin6`, GPIO piny (`pin1`, `pin2`, `pin5`, `pin6`, `buf-ena`), hodiny I2C (`i2c-clk`), číslo I2C adaptéru a název TTY pro UART senzory:

  | Port | `ev3dev,tty-name` | `ev3dev,i2c-adapter` | Řadič UART |
  | :--- | :--- | :--- | :--- |
  | `in1` | `ttyS1` | `3` | SoC `serial@10c000` |
  | `in2` | `ttyS0` | `4` | SoC `serial@42000` |
  | `in3` | `ttySU1` | `5` | PRU0 Soft-UART (`serial@30000`) |
  | `in4` | `ttySU0` | `6` | PRU0 Soft-UART (`serial@30000`) |

* **Výstupní porty (`outA`–`outD`, `ev3dev,ev3-output-port`)**:
  Obsahují ADC kanál `pin5` (`ti,ads7957`), GPIO pro detekci a řízení pinů (`pin1`, `pin2`, `pin5-det`, `pin5`, `pin6`), hardwarové PWM výstupy (`pwm@302000` pro `outA`/`outB`, `pwm@306000` pro `outC`, `pwm@307000` pro `outD`) a poduzel `motor` napojený na IIO kanály `"count"` a `"rate"` z `ev3-tacho-rpmsg@0`.

---

## 3. Ovladače LEGO EV3 a opravy jádra

### 3.1 Stavový automat autodetekce senzorů (`drivers/lego-linux-drivers/ev3/ev3_ports_in.c`)

V režimu `auto` (`EV3_INPUT_PORT_MODE_AUTO`) sleduje každý vstupní port jeden `delayed_work` (`ev3_input_port_poll_work`). Když se něco mění, běží každých **20 ms**, v klidu každých **50 ms**. Zařízení registruje a ruší přímo, bez dalších pomocných úloh:

* `SETTLE_CNT = 1` (20 ms) — doba ustálení po přepnutí portů do plovoucího stavu.
* `ADD_CNT = 18` (360 ms) — doba stabilního stavu pinů nutná pro potvrzení připojení senzoru.
* `REMOVE_CNT = 5` (100 ms) — doba pro potvrzení odpojení senzoru.

Stavy automatu (`enum connection_state`):
1. **`CON_STATE_INIT`**: Pokud není registrován senzor, uvede piny do plovoucího stavu (`ev3_input_port_float()`), nastaví `SENSOR_NONE` a přejde do `CON_STATE_INIT_SETTLE`.
2. **`CON_STATE_INIT_SETTLE`**: Počká 20 ms (`SETTLE_CNT`) a přejde do `CON_STATE_NO_DEV`.
3. **`CON_STATE_NO_DEV`**: Vyhodnocuje příznaky `pin_state_flags` (`PIN_STATE_FLAG_PIN2_LOW`, `PIN_STATE_FLAG_PIN1_LOADED` při `pin1_mv < 4900 mV`, `PIN_STATE_FLAG_PIN5_LOW`, `PIN_STATE_FLAG_PIN6_HIGH`). Jakmile zůstanou beze změny po dobu `ADD_CNT` (360 ms), rozhodne typ senzoru:
   * **Pin 2 je v logické 0 (`PIN2_LOW`)** -> NXT senzor (`CON_STATE_HAVE_NXT`): rozlišuje `SENSOR_NXT_COLOR`, `SENSOR_NXT_I2C`, `SENSOR_NXT_ANALOG` (včetně `SENSOR_TYPE_ID_NXT_LIGHT` / `NXT_TOUCH`). Pokud je napětí na pinu 1 v pásmu `850–950 mV` (`PIN1_TOUCH_LOW`–`PIN1_TOUCH_HIGH`), přejde do **`CON_STATE_TEST_NXT_TOUCH`**, kde po 20 ms ověří stabilitu napětí v toleranci `±10 mV` (`PIN1_TOUCH_VAR`).
   * **Pin 1 je zatížen (`PIN1_LOADED`)** -> EV3 senzor (`CON_STATE_HAVE_EV3`):
     * `pin1_mv > 3100 mV` (`PIN1_NEAR_PIN2`) -> `SENSOR_ERR` (detekován motor zkratující pin 1 a pin 2).
     * `pin1_mv < 100 mV` (`PIN1_NEAR_GND`) -> **`SENSOR_EV3_UART`** (digitální EV3 UART senzor).
     * Jinak **`SENSOR_EV3_ANALOG`** -> funkce `to_ev3_analog_sensor_type_id()` porovná napětí ID rezistoru s 14 definovanými pásmy (`PIN1_ID_01` = 206 mV až `PIN1_ID_14` = 2826 mV, tolerance `PIN1_ID_VAR` = ±50 mV; např. `PIN1_ID_02` = 417 mV odpovídá `LEGO_EV3_TOUCH_SENSOR_NAME`).
   * **Pin 6 je v logické 1 (`PIN6_HIGH`)** -> `CON_STATE_HAVE_I2C` (`SENSOR_NXT_I2C` pro senzory třetích stran bez uzemněného pinu 2).
   * **Pouze Pin 5 v logické 0** -> `CON_STATE_HAVE_PIN5_ERR` (`SENSOR_ERR`).
4. **Sledování odpojení (`CON_STATE_HAVE_NXT`, `CON_STATE_HAVE_EV3`, `CON_STATE_HAVE_I2C`, `CON_STATE_HAVE_PIN5_ERR`)**: Pokud podmínka připojení pomine na dobu `REMOVE_CNT` (100 ms), zavolá se `ev3_input_port_unregister_sensor` a automat se vrátí do `CON_STATE_INIT`.

Při změně `sensor_type` automat odešle `KOBJ_CHANGE` uevent.

**I2C senzory z NXT** obsluhuje `ev3/ev3_i2c.c`, který sběrnici vytváří programově na vodičích portu (hodiny pin 5, data pin 6, asi 9600 Hz). Senzory LEGO nerozumí opakovanému startu, proto se mezi zápisem a čtením posílá stop a jeden hodinový impuls navíc. Po zapojení `nxt_i2c_sensor_scan()` projde známé adresy; běžné hledání v jádře se nedá použít, protože ultrazvukový senzor má adresu 0x01, kterou jádro odmítá. Senzory, které se samy nepoznají, se připojí v režimu portu `other-i2c` zápisem do `/sys/bus/i2c/devices/i2c-<číslo>/new_device`.

Barevný senzor z NXT 2.0 systém pozná (`nxt-color`), ale ovladač pro něj není.

### 3.1.1 Testy ovladačů v emulátoru (`drivers/lego-linux-drivers/test`)

`run-qemu.sh` spustí jádro v QEMU (`versatilepb`, stejný procesor ARM926EJ-S, 64 MB RAM) se simulovaným motorem, senzory, ADC a reproduktorem (`ev3_mock.c`, `CONFIG_LEGOEV3_MOCK`). Simulovaný modul nesmí být v jádře pro kostku.

| Test | Co zkouší |
| :--- | :--- |
| `touch`, `hotplug`, `set_device`, `modes` | dotykový senzor, připojování a odpojování, režimy portů |
| `motor`, `motor_stress`, `kinds_motor` | velký a střední motor, motory NXT a Actuonix L12 |
| `kinds_analog` | analogové senzory NXT i jiných výrobců, rozpoznání senzorů EV3 podle odporu |
| `kinds_i2c` | všech 30 I2C senzorů ve všech režimech; simulovaný senzor čte jednotlivé bity na vodičích |
| `uart`, `kinds_uart` | barevný, ultrazvukový, gyroskopický a infračervený senzor EV3 a neznámý UART senzor |
| `battery`, `sound`, `idle` | baterie, zvuk, zatížení v klidu |

Názvy se píší za sebou oddělené čárkou, bez nich se spustí všechny. Simulace zkouší ovladače, ne elektroniku: displej, tlačítka, LED, firmware PRU a skutečné časování sběrnic se dají ověřit jen na kostce.

### 3.2 Daemon pro UART Line Discipline (`system/ev3-uart-ld.c`)

Když `ev3_ports_in.c` detekuje `SENSOR_EV3_UART`, přepne pinctrl portu do stavu `"uart"`, povolí `buf_ena_gpio` a zaregistruje dummy zařízení `ev3-uart-host`. Samotný protokol EV3 UART senzorů však v jádře zajišťuje linková disciplína **`N_LEGOEV3` (číslo 29)** z modulu `drivers/lego-linux-drivers/sensors/ev3_uart_sensor_ld.c`.

Protože minimální BusyBox userspace nepoužívá plnohodnotný `udev` se spouštěním `ldattach`, nahrazuje jej nativní C daemon `ev3-uart-ld` (`system/ev3-uart-ld.c`):
* Sleduje mapování všech 4 vstupních portů:
  * `in1` -> `/dev/ttyS1`
  * `in2` -> `/dev/ttyS0`
  * `in3` -> `/dev/ttySU1`
  * `in4` -> `/dev/ttySU0`
* Každých **300 ms** (`usleep(300000)`) prohledává `/sys/class/lego-port/*` a kontroluje soubory `address`, `driver_name` (`"ev3-uart-host"`) a `status` (`"ev3-uart"`).
* Jakmile detekuje UART senzor a port ještě nemá otevřený deskriptor, otevře příslušné TTY (`O_RDWR | O_NOCTTY | O_NONBLOCK`) a zavolá `ioctl(fd, TIOCSETD, &ldisc)` s `N_LEGOEV3` (`29`).
* Po odpojení senzoru vrátí disciplínu zpět na `N_TTY` a deskriptor zavře. Události loguje na `stdout` a do `/media/bootfs/uart_ld.log`.

### 3.3 Oprava stavu UDC při suspend/resume (`kernel/linux-7.3.1/drivers/usb/musb/musb_gadget.c`)

V ovladači USB MUSB gadgetu byla v `musb_gadget.c` opravena správa stavu USB zařízení (`musb->g.state`) při přechodu sběrnice do úsporného režimu a při jejím probuzení:

* V `musb_g_suspend()` (řádek 1963) se ve stavu `OTG_STATE_B_PERIPHERAL` nastaví `musb->is_suspended = 1` a stav gadgetu se změní voláním `usb_gadget_set_state(&musb->g, USB_STATE_SUSPENDED)`.
* V `musb_g_resume()` (řádky 1934–1935) se při návratu ze suspendu ve stavech `OTG_STATE_B_WAIT_ACON` a `OTG_STATE_B_PERIPHERAL` kontroluje předchozí stav a pokud platí `musb->g.state == USB_STATE_SUSPENDED`, obnoví se stav gadgetu pomocí `usb_gadget_set_state(&musb->g, USB_STATE_CONFIGURED)` ještě před zavoláním `musb->gadget_driver->resume(&musb->g)`.

Tato oprava zajišťuje, že UDC rozhraní v sysfs správně hlásí aktivní stav `configured` po probuzení USB komunikace s hostitelským PC.

---

## 4. PRU firmware (`firmware/pru-firmware/ev3-pru1`)

Koprocesor PRU1 na SoC AM1808 zajišťuje v reálném čase čtení kvadraturních enkodérů všech 4 motorů (`A`–`D`) a generování PWM pro 4 stavové LED kostky EV3.

### 4.1 Sestavení pomocí TI PRU CGT (`clpru`)

Makefile v `firmware/pru-firmware/ev3-pru1/Makefile` používá sadu **TI PRU Code Generation Tools** (`PRU_CGT ?= /usr/share/ti/cgt-pru`, kompilátor `clpru`, archivátor `arpru`):
* Nejprve sestaví knihovnu `rpmsg_lib.lib` z `../pru-software-support-package/lib/src/rpmsg_lib`.
* Přeloží `main.c` s příznaky `-v1 -O2 -DAM18XX --endian=little --hardware_mac=off` a slinkuje jej s linker skriptem `AM18xx_PRU.cmd` (`--stack_size=0x100 --heap_size=0x100`) do výsledného ELF firmwaru `firmware/pru-firmware/ev3-pru1/gen/ev3-pru1.fw` (velikost **69 800 B** / ~69 KiB).

### 4.2 Architektura a funkce (`main.c`, `resource_table.h`)

* **RPMsg komunikace**: `resource_table.h` definuje `custom_resource_table` v sekci `.resource_table` se dvěma vringy (`vring0`, `vring1`, velikost 16). Po startu firmware čeká na příznak `VIRTIO_CONFIG_S_DRIVER_OK` od Linuxu a zaregistruje RPMsg kanál `"ev3-tacho-rpmsg"` (přerušení `EVENT_FROM_ARM = 61`, `EVENT_TO_ARM = 60`, `HOST_INT = 1 << 31`).
* **Sdílená paměť (`0x80002000`)**: Struktura `ev3_pru_tacho_remote_data` je mapována na `REMOTE_DATA_ADDR = 0x80002000` (8 KiB za začátkem 128KiB sdílené RAM, protože prvních 8 KiB `0x80000000`–`0x80001FFF` využívá PRU0 Soft-UART). Obsahuje kruhové buffery `position[4][256]`, `timestamp[4][256]`, ukazatele `head[4]` a pole stříd `pwm[4]`. Adresu `REMOTE_DATA_ADDR` si Linux vyžádá zprávou `EV3_PRU_TACHO_MSG_DATA_ADDR`.
* **Tachometry a PWM LED**: V hlavní smyčce PRU1 čte 24MHz časovač `TIMER64P0.TIM34`, vyhodnocuje kvadraturní stavy `INTx`/`DIRx` pro `EV3_PRU_TACHO_A`–`D` (zápis do kruhového bufferu při změně polohy nebo po 50 ms) a aktualizuje softwarové PWM pro 4 LED (`GPIO 6[13]`, `6[7]`, `6[14]`, `6[12]`) s frekvencí **~366 Hz** (`24 MHz / 256 / 256`).

### 4.3 Instalace a vestavění do jádra

Funkce `build_firmware()` v `build.sh` po přeložení (případně ze záložního prebuilt souboru v `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw`, pokud `clpru` není nainstalován) nakopíruje `ev3-pru1.fw` na dvě místa:
1. **`rootfs_overlay/lib/firmware/ev3-pru1.fw`** -> v cílovém souborovém systému dostupné v `/lib/firmware/ev3-pru1.fw`.
2. **`kernel/linux-7.3.1/firmware/ev3-pru1.fw`** -> díky volbě `CONFIG_EXTRA_FIRMWARE` je firmware přímo zakompilován do obrazu jádra (`uImage`), takže jej `ev3dev,da850-pru-rproc` může zavést ihned při startu jádra ještě před připojením rootfs.
