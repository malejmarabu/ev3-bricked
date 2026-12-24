# 01 — Architektura systému BRICKED EV3 OS a build pipeline

Tento dokument popisuje celkovou architekturu operačního systému **BRICKED EV3 OS** (EV3 Clean OS), rozložení zdrojového repozitáře a kompletní sestavovací (build) pipeline řízenou soubory `Makefile` a `build.sh`.

---

## 1. Celková architektura BRICKED EV3 OS

**BRICKED EV3 OS** je odlehčená, kompletně ze zdrojových kódů sestavená linuxová distribuce pro programovatelnou kostku **LEGO MINDSTORMS EV3**. Systém je navržen s důrazem na nízkou paměťovou stopu, rychlý start a přímý přístup k periferiím bez režie těžkých desktopových či init systémů (`systemd`).

### 1.1 Cílový hardware (LEGO MINDSTORMS EV3)

| Parametr | Specifikace |
| :--- | :--- |
| **SoC / CPU** | Texas Instruments **AM1808 / DA850**, jádro **ARM926EJ-S** (ARMv5TE, 300–456 MHz) |
| **ABI a překlad** | `arm-linux-gnueabi` (soft-float: `-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft`) |
| **Operační paměť** | **64 MiB DDR2 RAM** (sdílená mezi linuxovým jádrem, framebufferem, nativními službami a případnou JVM) |
| **Koprocesory** | 2× TI PRU (PRU0, PRU1) v subsystému PRUSS — PRU1 běží zakázkový firmware `ev3-pru1.fw` pro přesné PWM a kvadraturní enkodéry tacho-motorů |
| **Displej** | Monochromatický LCD **178 × 128 px**, řadič **Sitronix ST7586** na sběrnici SPI (DRM framebuffer `/dev/fb0`) |
| **Úložiště** | microSD karta se dvěma oddíly: `EV3BOOT` (FAT32, 32 MiB) + `EV3ROOT` (ext4, zbytek kapacity) |

### 1.2 Softwarové vrstvy systému

```
┌────────────────────────────────────────────────────────────────────────┐
│  Uživatelské rozhraní & aplikace                                       │
│   • C++20 ev3menu (/usr/bin/ev3menu) — primární menu (přes startmenu)  │
│   • CLI nástroj ev3ctl (/usr/bin/ev3ctl)                               │
│   • Programy v C++, Pythonu, MicroPythonu a Javě (bricked.jar, jrun)   │
├────────────────────────────────────────────────────────────────────────┤
│  Knihovny a systémové služby                                           │
│   • libev3core (.so/.a) — C++20 & C-ABI hardwarový engine              │
│   • libev3native.so — JNI vazba Javy na libev3core                     │
│   • ev3_init (PID 1 /sbin/init), shutdown, ev3-uart-ld                 │
│   • ev3netd — USB, Wi-Fi, Bluetooth (BlueZ 5.79 + D-Bus), SSH          │
│   • ev3link — programy spuštěné z počítače, VS Code a IntelliJ IDEA    │
├────────────────────────────────────────────────────────────────────────┤
│  Základní userspace                                                    │
│   • BusyBox (základní UNIX utility a shell)                            │
│   • glibc runtime z cross-toolchain sysrootu + libstdc++.so*           │
├────────────────────────────────────────────────────────────────────────┤
│  Linuxové jádro 7.3.1 (uImage = zImage + da850-lego-ev3.dtb)           │
│   • DRM ovladač st7586, LEGO ovladače motorů/senzorů/baterie v jádře   │
│   • PRU firmware ev3-pru1.fw (RPMsg / virtio komunikace s PRU1)        │
├────────────────────────────────────────────────────────────────────────┤
│  Zavaděč U-Boot (boot.scr <- boot.cmd)                                 │
└────────────────────────────────────────────────────────────────────────┘
```

#### Klíčové komponenty

1. **Linux 7.3.1 (`kernel/linux-7.3.1/`)**
   - Zkompilován do `zImage`, ke kterému je připojen Device Tree Blob `da850-lego-ev3.dtb` (`zImage.dtb`), a následně zabalen nástrojem `mkimage` do U-Boot obrazu `uImage` (adresa zavedení i vstupní bod `0xc0008000`, název `Linux-7.3.1-BRICKED`).
   - Jádro obsahuje integrované ovladače pro LEGO EV3 periferie (motory, senzory, I2C, napájení/baterii, displej ST7586) i podporu modulů instalovaných do `/lib/modules/`.
2. **BusyBox + glibc**
   - BusyBox (`busybox/`) poskytuje základní POSIX/UNIX nástroje a shell `sh`.
   - Dynamické linkování zajišťuje `glibc` zkopírovaná přímo ze sysrootu použitého ARM cross-kompilátoru (`ld-linux*.so*`, `libc.so*`, `libm.so*`, `libpthread.so*`, `libdl.so*`, `librt.so*`, `libresolv.so*`, `libnss_*.so*`, `libgcc_s.so*`, `libstdc++.so*`).
   - Vyhledávací cesty dynamického linkeru jsou zapsány v `/etc/ld.so.conf`: `/lib`, `/usr/lib`, `/home/root/bricked/lib`.
3. **Vlastní PID 1 (`ev3_init`) a boot konfigurace**
   - Namísto `sysvinit` nebo `systemd` běží jako `/sbin/init` nativní C binárka `ev3_init`.
   - Připojuje pseudo-souborové systémy (`/proc`, `/sys`, `/dev`, `/dev/pts`, `/dev/shm`) a bootovací oddíl `/media/bootfs`, odpojuje `vtconsole` pro uvolnění `/dev/fb0`, načítá `/media/bootfs/EV3BOOT.INI` (úroveň logování, `MENU`, `WATCHDOG`, `BOOTANI`, nastavení JVM) a spouští iniciační skripty `/etc/init.d/S##*`.
4. **C++20 nativní menu (`ev3menu`) a HAL (`libev3core`)**
   - `libev3core` (`system/libev3core/`) je C++20 knihovna (sdílená i statická) s C-ABI vrstvou pro přístup k motorům, senzorům, portům, displeji, zvuku, událostem a fontům.
   - `ev3menu` (`system/ev3-menu/`) je nativní C++20 grafické menu běžící přímo nad framebufferem. Spouští ho skript `/home/root/bricked/bin/startmenu`.
5. **Java**
   - V `rootfs_overlay/home/root/bricked/ejre1.8.0_211` je Oracle Embedded JRE 1.8.0, jen pro vlastní sestavení. Bez něj se Java instaluje příkazem `ev3 java` (OpenJDK 8 od Azulu), viz [kapitola 11](./11-pocitac-a-ide.md).
   - API tvoří `bricked.jar`. Vzniká ze `system/ev3classes/src`. Programy spouští `jrun`.
   - Rychlý start zajišťuje archiv tříd `classes.jsa`, viz [kapitola 06](./06-programovani.md).

---

## 2. Rozložení repozitáře

| Cesta | Účel a obsah |
| :--- | :--- |
| `Makefile` | Uživatelské rozhraní pro build (`make <cíl>`). Deleguje jednotlivé cíle na `bash ./build.sh <cíl>`, kromě `menuconfig` a `help`. |
| `build.sh` | Hlavní orchestrační skript celé build pipeline (`set -euo pipefail`). Řídí překlad, inkrementální stampy, skládání rootfs i tvorbu SD obrazu. |
| `boot.cmd` | Zdrojový textový skript pro zavaděč U-Boot (`setenv verify`, `fatload`, `setenv bootargs`, `bootm`). |
| `kernel/` | Zdrojové kódy linuxového jádra v `kernel/linux-7.3.1/` (včetně `.config`, DTS/DTB pro `da850-lego-ev3` a cílového `firmware/ev3-pru1.fw`). |
| `busybox/` | Zdrojové kódy BusyBoxu pro sestavení základního userspace do `build/rootfs_staging`. |
| `firmware/` | Zdrojové kódy PRU mikrokódu v `firmware/pru-firmware/` (`ev3-pru1/main.c`, `AM18xx_PRU.cmd`, `pru-software-support-package/`). |
| `drivers/` | Adresář `drivers/lego-linux-drivers/` se zdrojovými podklady LEGO ovladačů a záložním předkompilovaným `ev3/firmware/ev3-pru1.fw`. Samotné ovladače senzorů, motorů a I2C jsou integrovány v `kernel/linux-7.3.1/`. |
| `system/` | Veškerý vlastní systémový a aplikační software:<br>• `native/` — C démoni `ev3_init`, `shutdown`, `jrun`<br>• `libev3core/` — C++20/C-ABI hardwarová knihovna<br>• `libev3native/` — JNI knihovna `libev3native.so`<br>• `ev3-menu/` — nativní C++20 menu (`ev3menu`)<br>• `ev3ctl/` — C++20 CLI nástroj (`ev3ctl`)<br>• `ev3-uart-ld.c` — démon UART line discipline<br>• `ev3netd/` — síťová služba a příkaz `ev3net`<br>• `ev3classes/` — zdroje Java API<br>• `java_samples/` — ukázkové programy<br>• `build_java.sh` — překlad API a ukázek<br>• `bootconfig/EV3BOOT.INI` — produkční boot konfigurace |
| `rootfs_overlay/` | Statická kostra kořenového systému (konfigurace `/etc/`, init skripty `/etc/init.d/`, `startmenu`, JRE `ejre1.8.0_211`, výstup buildů BlueZ/D-Bus). |
| `scripts/` | Pomocné skripty pro build a validaci:<br>• `check_rootfs_libs.sh` — kontrola sdílených knihoven všech ELF binárek ve staging rootfs<br>• `build_bt_minimal.sh` — stažení a cross-kompilace minimálního D-Bus + BlueZ stacku<br>• `install_python.sh` — Python, MicroPython a modul `ev3core`<br>• `install_network.sh` — SSH server a firmware Wi-Fi adaptérů<br>• `build_java_cache.sh` — archiv tříd pro rychlý start Javy (potřebuje `qemu-arm`) |
| `build/` | Pracovní adresář vytvářený při buildu (`uImage`, `boot.scr`, `java/`, `bin/`, `lib/`, `modules/`, `rootfs_staging/`, `.stamps/`, `dl/`, `bt_build/`, `bt_sysroot/`). |
| `output/` | Výstupní adresář obsahující finální obraz SD karty `bricked-ev3-os.img`. |

---

## 3. Build pipeline v `Makefile` a `build.sh`

### 3.1 Konfigurace prostředí a detekce toolchains

Skript `build.sh` podporuje následující proměnné prostředí:

* `CROSS_COMPILE` — pokud není nastavena, automaticky se hledá v pořadí: `arm-linux-gnueabi-`, `arm-buildroot-linux-gnueabi-`, `arm-linux-` (výchozí fallback `arm-linux-gnueabi-`).
* `TOOLCHAIN_LIB_DIR` — zjišťuje se přes `"$CC" -print-file-name=libc.so` (fallback `/usr/arm-linux-gnueabi/lib`).
* `MAKE_JOBS` — počet paralelních vláken `make` (výchozí `$(nproc)`).
* `IMG_SIZE_MB` — celková velikost obrazu SD karty v MiB (výchozí `512`).
* `BOOT_SIZE_MB` — velikost FAT32 boot oddílu v MiB (výchozí `32`).
* `PRU_CGT` — cesta k TI PRU Code Generation Tools pro `clpru` (výchozí `/usr/share/ti/cgt-pru`).
* `FORCE=1` — vynutí překompilování bez ohledu na inkrementální stampy.
* `DEBUG=1` — zapne `set -x` pro trasování příkazů v `build.sh`.

Před spuštěním kompilačních kroků funkce `check_tools` ověří přítomnost nástrojů na hostiteli: `$CC`, `$CXX`, `mkimage`, `parted`, `mkfs.vfat`, `mkfs.ext4`, `losetup`, `kpartx`, `make`, `cmake`, `curl`, `readelf` a `unzip`. Překlad Javy potřebuje `javac` a `jar`.

### 3.2 Přehled všech cílů (`Makefile` & `build.sh`)

| Cíl | Funkce v `build.sh` / akce | Co přesně provádí |
| :--- | :--- | :--- |
| `all` | `check_tools`, `build_firmware`, `build_kernel`, `build_native`, `build_java`, `build_bootscr`, `populate_rootfs`, `build_image`, `build_update` | Kompletní build celého OS od firmware a jádra až po 512 MiB obraz `output/bricked-ev3-os.img`. |
| `kernel` | `build_kernel` | Ověří `kernel/linux-7.3.1/.config`, přeloží `zImage`, `dtbs` a `modules`, nainstaluje moduly do `build/modules`, spojí `zImage` + `da850-lego-ev3.dtb` do `zImage.dtb` a přes `mkimage` (`-a 0xc0008000 -e 0xc0008000`) vytvoří `build/uImage`. |
| `drivers` | `build_drivers` | Informativní no-op cíl: zkontroluje přítomnost `drivers/lego-linux-drivers` a vypíše, že ovladače senzorů, motorů a I2C jsou již přímo ve stromu jádra. |
| `firmware` | `build_firmware` | Pokud je dostupný kompilátor `clpru`, přeloží `firmware/pru-firmware/ev3-pru1` z C zdrojáků (`gen/ev3-pru1.fw`). Jinak použije předkompilovaný `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw`. Výsledek nakopíruje do `rootfs_overlay/lib/firmware/ev3-pru1.fw` i do `kernel/linux-7.3.1/firmware/ev3-pru1.fw`. |
| `busybox` | `build_busybox` | Pokud v `busybox/` chybí `.config`, vygeneruje `defconfig`. Poté přeloží BusyBox a nainstaluje jej do `build/rootfs_staging` (`CONFIG_PREFIX`). |
| `native` | `build_native` | Sestaví:<br>1. `libev3core` (CMake -> `libev3core.so`, `libev3core.a`)<br>2. `ev3menu` (CMake -> `build/bin/ev3menu` a `rootfs_overlay/usr/bin/ev3menu`)<br>3. `ev3-uart-ld` (`$CC -O2`)<br>4. `system/native` (`ev3_init`, `shutdown`, `jrun`, `ev3growfs`)<br>5. `libev3native.so` (`system/libev3native`)<br>6. `ev3ctl` (`system/ev3ctl`)<br>7. Minimální D-Bus + BlueZ přes `scripts/build_bt_minimal.sh` (`expat 2.6.4`, `zlib 1.3.1`, `libffi 3.4.6`, `glib 2.56.4`, `dbus 1.14.10`, `readline 8.2`, `bluez 5.79`)<br>8. `ev3netd` (`system/ev3netd`). |
| `java` | `build_java` | Skriptem `system/build_java.sh` přeloží `bricked.jar` a 13 ukázek do `build/java/`. |
| `bootscr` | `build_bootscr` | Zkompiluje `boot.cmd` do binárního U-Boot skriptu `build/boot.scr`. |
| `update` | `scripts/build_update.py` | Z hotového systému vytvoří soubor `output/bricked-<verze>.ev3update` pro aktualizaci kostky bez vyndání karty ([docs/11](11-pocitac-a-ide.md)). Je součástí `all`. Číslo verze je v souboru `VERSION`. |
| `docs` | `scripts/build_docs.py` | Vytvoří dokumentaci všech jazyků v `output/docs/`. Potřebuje jen Python a JDK. Skončí chybou, když veřejná funkce nemá popis nebo odkaz nikam nevede. |
| `image` | `build_image` (+ předchozí kroky) | Vyžaduje oprávnění `root` (`require_root`). Spustí stejnou sekvenci jako `all` (díky stampům se nezměněné části přeskočí), sestaví `rootfs_staging` a vygeneruje `output/bricked-ev3-os.img`. |
| `clean` | `clean_all` | Smaže obsah `build/*` a `output/*` a zavolá `make ARCH=arm clean` v `kernel/linux-7.3.1` a `busybox`. |
| `menuconfig` | *(pouze v `Makefile`)* | Spustí `make -C kernel/linux-7.3.1 ARCH=arm CROSS_COMPILE=arm-linux-gnueabi- menuconfig`. |

---

### 3.3 Inkrementální build stampy (`build/.stamps/*.stamp`)

Aby opakované sestavení netrvalo zbytečně dlouho (zejména jádro a BlueZ), používá `build.sh` mechanismus časových razítek v adresáři `build/.stamps/` řízený funkcemi `needs_rebuild` a `mark_built`:

```bash
needs_rebuild <stamp_name> <output_path> <input_paths...>
```

**Logika vyhodnocení `needs_rebuild`:**
1. Pokud je nastaveno `FORCE=1`, okamžitě vrací `0` (nutný rebuild).
2. Pokud neexistuje výstupní soubor/adresář `<output_path>` **nebo** neexistuje `build/.stamps/<stamp_name>.stamp`, vrací `0`.
3. Pro každou vstupní cestu v `<input_paths...>` spustí `find`, který hledá jakýkoli běžný soubor novější než `.stamp` (`-newer "$stamp"`), přičemž **ignoruje**:
   - adresáře: `.git`, `build`, `gen`, `.tmp_versions`
   - dočasné/generované soubory: `*.o`, `*.ko`, `*.mod*`, `*.cmd`, `*.d`, `modules.*`
4. Pokud je nalezen alespoň jeden novější soubor, vrací `0`; jinak vrací `1` (krok se přeskočí). Po úspěšném sestavení funkce `mark_built` provede `touch "$STAMP_DIR/${1}.stamp"`.

**Přehled stampů v `build.sh`:**
* `kernel.stamp` — hlídá `build/uImage` proti `.config`, `ev3-pru1.fw`, `arch/arm/boot/dts/ti/davinci`, `drivers`, `drivers/lego-linux-drivers` (samostatně, `find` neprochází symlink `drivers/lego`), `kernel`, `mm`, `fs`, `net`, `include`, `sound`, `crypto`, `lib`, `init`.
* `firmware.stamp` — hlídá `kernel/linux-7.3.1/firmware/ev3-pru1.fw` proti `firmware/pru-firmware/ev3-pru1` a záložnímu `drivers/lego-linux-drivers/ev3/firmware/ev3-pru1.fw`.
* `bt_minimal.stamp` — hlídá `rootfs_overlay/usr/libexec/bluetooth/bluetoothd` proti `scripts/build_bt_minimal.sh`.
* `java.stamp` — hlídá `build/java/bricked.jar` proti `system/ev3classes/src`, `system/java_samples/src` a `system/build_java.sh`.
* `bootscr.stamp` — hlídá `build/boot.scr` proti `boot.cmd`.

*(Poznámka: `ev3-uart-ld` nepoužívá stamp, ale přímé porovnání `ev3-uart-ld.c -nt build/bin/ev3-uart-ld`; `libev3native` při `FORCE=1` volá `make clean`.)*

---

### 3.4 Sestavení `rootfs_staging` a kontrola knihoven (`scripts/check_rootfs_libs.sh`)

Funkce `populate_rootfs` sestavuje finální kořenový systém v `build/rootfs_staging/` v přísném pořadí, aby nedošlo k přepsání nově přeložených artefaktů starými soubory z overlaye:

1. Vyčistí `build/rootfs_staging/` a vytvoří základní FHS adresáře (`/bin`, `/sbin`, `/usr/bin`, `/usr/sbin`, `/usr/lib`, `/lib`, `/etc`, `/proc`, `/sys`, `/dev`, `/tmp` s právy `1777`, `/root`, `/var/run`, `/var/log`, `/home/root`, `/media/bootfs`).
2. Nainstaluje BusyBox (`build_busybox`).
3. Zkopíruje `glibc` runtime z `$TOOLCHAIN_LIB_DIR` do `/lib/` a `libstdc++.so*` do `/usr/lib/`.
4. Zkopíruje do `/lib/modules/` jen moduly odpovídající verzi jádra v `include/config/kernel.release`; když chybí, build skončí chybou.
5. **Aplikuje `rootfs_overlay/`** — záměrně **před** kopírováním čerstvě zkompilovaných binárek a knihoven.
6. Nainstaluje PID 1 `ev3_init` jako `/sbin/init`, zbývající binárky z `build/bin/` do `/usr/bin/` (a do `/home/root/bricked/bin/`), `libev3native.so` do `/usr/lib/` a `/home/root/bricked/lib/`, `libev3core.so`/`.a` a hlavičky `/usr/include/ev3/`.
7. Zkopíruje `libstdc++.so*` také do `/lib/`, zapíše `/etc/ld.so.conf`, předvytvoří device nody `/dev/input/event0` (`c 13 64`) a `/dev/fb0` (`c 29 0`). Ještě předtím nainstaluje Java API s ukázkami, Python a MicroPython (`scripts/install_python.sh`) a SSH s firmwarem Wi-Fi (`scripts/install_network.sh`). Nakonec vytvoří archiv tříd Javy (`scripts/build_java_cache.sh`).
8. Spustí **`scripts/check_rootfs_libs.sh`**:
   - Najde všechny ELF soubory v `build/rootfs_staging` (`readelf -h`).
   - Pro každý ELF vytáhne z `readelf -d` všechny závislosti `Shared library: [...]`.
   - Ověří, že každá požadovaná knihovna existuje v alespoň jednom z 6 vyhledávacích adresářů uvnitř staging rootfs:
     - `/lib`, `/usr/lib`, `/home/root/bricked/lib`
     - `/home/root/bricked/ejre1.8.0_211/lib/arm`, `.../jli`, `.../client`
   - Pokud některá knihovna chybí, vypíše `MISSING: <binárka> (<cesta>) needs <knihovna>` a skončí s návratovým kódem `1` (což okamžitě zastaví celý build před tvorbou obrazu).

---

### 3.5 U-Boot skript (`boot.cmd` -> `boot.scr`)

Zdrojový soubor `boot.cmd` v kořeni repozitáře obsahuje čtyři příkazy pro zavaděč U-Boot:

```text
setenv verify n
fatload mmc 0 0xc0007fc0 uImage
setenv bootargs "console=tty0 root=/dev/mmcblk0p2 rootfstype=ext4 rw rootwait panic=10 lpj=749568 printk.time=1 driver_async_probe=ohci-da8xx"
bootm 0xc0007fc0
```

* **`0xc0007fc0`**: Adresa v RAM, kam U-Boot načte `uImage`. Protože `uImage` začíná 64bajtovou hlavičkou U-Bootu (`0x40` B), samotný payload `zImage.dtb` se po odpočtu hlavičky ocitne přesně na adrese `0xc0008000` (shodné s `-a 0xc0008000 -e 0xc0008000` při volání `mkimage` v `build_kernel`).
* **`bootargs`**: Nastavuje konzoli na `tty0`, kořenový oddíl na druhý oddíl SD karty (`/dev/mmcblk0p2`) v režimu čtení/zápis (`rw`), čekání na inicializaci MMC (`rootwait`) a automatický restart po 10 s při kernel panice (`panic=10`).
* **Rychlejší start**: `verify n` vynechá kontrolní součet celého jádra (U-Boot ho počítá bez cache), `lpj` je hotový výsledek kalibrace čekání pro 300 MHz a jádro je zabalené LZO, které se rozbaluje rychleji než gzip. `driver_async_probe` připravuje USB řadič souběžně s kartou.
* **Překlad**: `mkimage -C none -A arm -T script -d boot.cmd build/boot.scr`.

---

### 3.6 Vytvoření 512 MiB obrazu SD karty (`build_image`)

Funkce `build_image` vyžaduje práva `root` (kvůli práci s loop zařízením a `kpartx`) a vytváří výsledný soubor `output/bricked-ev3-os.img`:

1. **Alokace surového obrazu:** `dd if=/dev/zero` o velikosti `IMG_SIZE_MB` (výchozí **512 MiB**).
2. **Rozdělení oddílů (`parted --script`, tabulka `msdos`):**
   - **Oddíl 1 (`EV3BOOT`):** `primary fat32`, rozsah `1MiB` až `33MiB` (`1 + BOOT_SIZE_MB`, tj. **32 MiB**), nastaven příznak `boot on`, naformátován pomocí `mkfs.vfat -F 32 -n EV3BOOT`.
   - **Oddíl 2 (`EV3ROOT`):** `primary ext4`, rozsah `33MiB` až `100%` (zbývajících ~479 MiB), naformátován pomocí `mkfs.ext4 -F -L EV3ROOT`.
3. **Připojení a naplnění obsahu:**
   - Přes `losetup -f --show` a `kpartx -av` se zpřístupní mapování `/dev/mapper/<loop>p1` a `p2`, která se připojí do dočasných adresářů `/tmp/bricked_boot.XXXXXX` a `/tmp/bricked_root.XXXXXX`.
   - Do oddílu `EV3ROOT` (`p2`) se zkopíruje kompletní obsah `build/rootfs_staging/`.
   - Do oddílu `EV3BOOT` (`p1`) se nahraje `build/uImage`, `build/boot.scr` a (pokud existuje) `system/bootconfig/EV3BOOT.INI`.
4. **Synchronizace a bezpečný úklid:**
   - Po `sync` se vždy (i při chybě nebo přerušení signály `EXIT`, `INT`, `TERM`) spustí handler `cleanup`, který odpojí oba oddíly, odebere mapování `kpartx -dv`, uvolní loop zařízení `losetup -d` a smaže dočasné adresáře.
