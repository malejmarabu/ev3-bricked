# Init systém, služby a správa paměti (EV3 Clean OS)

Tento dokument popisuje nízkoúrovňovou inicializaci uživatelského prostoru (userspace) operačního systému **BRICKED / EV3 Clean OS** pro LEGO MINDSTORMS EV3 (SoC TI AM1808, ARM926EJ-S @ 300 MHz, 64 MiB RAM). Pokrývá vlastní proces PID 1 (`ev3_init`), nativní utility, modulární init skripty v `/etc/init.d/`, správu paměti (zram) a systémové uživatele a skupiny.

---

## 1. Přehled startovací sekvence (PID 1: `ev3_init`)

Vlastní supervizor **`ev3_init`** ([system/native/src/ev3_init.c](../../system/native/src/ev3_init.c)) nahrazuje standardní SysV init / BusyBox init. Běží jako **PID 1** a kombinuje časnou inicializaci souborových systémů, správu napájení (bateriový supervizor), úvodní animaci na LCD, paralelní spouštění služeb, dohled nad GUI menu a čisté vypnutí systému.

```
Jádro Linuxu
   │
   ▼ (exec /sbin/init -> ev3_init, PID 1)
1. Hygiena PID 1 & proměnné prostředí (PATH, HOME, BRICKED_HOME)
   │
2. early_mounts(): /proc, /sys, /dev, /dev/pts, /dev/shm, /media/bootfs, /run -> /var/run
   │
3. release_console() + prepare_dev_nodes() (/dev/fb0, /dev/input/event0..1)
   │
4. open_logs() (/tmp/logfile + /media/bootfs/boot.log) & signal handlers
   │
5. Hardware (libev3core: LED zelená, čtení HW-Rev, BT-MAC, napětí baterie)
   │
6. load_boot_ini() (/media/bootfs/EV3BOOT.INI)
   │
   ├──► [BOOTANI=1] splash_thread (zapne displej, animace s nízkou prioritou)
   │
7. Spuštění GUI menu (výchozí /usr/bin/ev3menu)
   │   └── menu oznámí /var/run/menu_ready -> animace se zavře (0,4 s) -> menu se vykreslí
   │
8. run_init_services() (/etc/init.d/S##* po prioritních skupinách, max 2 souběžně)
   │   └── /var/run/bootlock_done, časy startu a dmesg_boot.log na kartu, vlákna pro baterii a watchdog
   │
9. Smyčka supervizoru (reap osiřelých procesů + restart menu při pádu)
   │
   ▼ (SIGUSR1/SIGUSR2/SIGPWR = poweroff, SIGINT/SIGTERM = reboot, nebo kritická baterie)
10. do_shutdown(): SIGTERM/SIGKILL dětem -> stop motorů -> dmesg.log -> shutdown animace -> umount bootfs -> reboot()
```

### 1.1 Časná inicializace a připojení souborových systémů (`early_mounts`)

Při startu jako PID 1 provede `ev3_init` základní nastavení prostředí (`chdir("/")`, `umask(0)`) a nastaví proměnné `PATH` (`/usr/local/bin:/usr/bin:/bin:/usr/local/sbin:/usr/sbin:/sbin:/home/root/bricked/bin`), `HOME=/home/root`, `USER=root` a `BRICKED_HOME=/home/root/bricked`.

Funkce `early_mounts()` následně připojí jádrové pseudo-souborové systémy a oddíly:

| Cíl | Zdroj | Typ FS | Příznaky / poznámka |
| :--- | :--- | :--- | :--- |
| `/proc` | `proc` | `proc` | Informace o procesech a jádře |
| `/sys` | `sysfs` | `sysfs` | Rozhraní ovladačů a zařízení (např. `vtconsole`, `zram0`, `hci0`) |
| `/dev` | `devtmpfs` | `devtmpfs` | Dynamické uzly zařízení |
| `/dev/pts` | `devpts` | `devpts` | Pseudoterminály (SSH, sériový port Bluetooth) |
| `/dev/shm` | `tmpfs` | `tmpfs` | Sdílená paměť POSIX |
| `/media/bootfs` | `/dev/mmcblk0p1` | `vfat` | `MS_NOATIME`, `errors=continue` (FAT32 boot oddíl s `EV3BOOT.INI` a logy) |
| `/tmp` | *(adresář)* | `tmpfs` / rootfs | Práva `01777` |
| `/run` | `tmpfs` | `tmpfs` | `MS_NOSUID \| MS_NODEV`, `mode=0755`; podadresář `/run/dbus` |
| `/var/run` | `/run` | symlink | Pokud `/var/run` existuje jako reálný adresář, je odstraněn (`rmdir`) a nahrazen symlinkem na `/run` |

### 1.2 Uvolnění konzole, uzly zařízení a logování

- **`release_console()`**: Zapíše `"0"` do `/sys/class/vtconsole/vtcon0/bind` a `vtcon1/bind`. Tím odpojí textovou virtuální konzoli od framebufferu, aby jádrové hlášky (`printk`) nepřepisovaly grafiku bootovací animace a GUI menu na `/dev/fb0`.
- **`prepare_dev_nodes()`**: Pro případ jádra bez `devtmpfs` vytvoří záložní znakové uzly s právy `0666`: `/dev/input/event0` (`13:64`), `/dev/input/event1` (`13:65`) a `/dev/fb0` (`29:0`). Displej zapíná až animace nebo menu, aby na něj PID 1 nečekal.
- **`install_update()`**: Když existuje `/.update/state`, nainstaluje aktualizaci připravenou počítačem ([update.c](../../system/native/src/update.c)) a spustí se znovu, po změně jádra restartuje kostku. Nic jiného v té chvíli neběží. Staré soubory drží v `/.update/old`, dokud menu nefunguje 10 s. Když se to třikrát nepovede, vrátí je. `ev3_init` je kvůli tomu sestavený staticky: naběhne i s napůl vyměněnou knihovnou C.
- **`open_logs()`**: Otevře dva logovací deskriptory s příznakem `O_APPEND` (zápisy z forknutých procesů se tak navzájem nepřepíší):
  - `/tmp/logfile` — volatilní log v RAM (vždy dostupný, přežije odpojení `bootfs`).
  - `/media/bootfs/boot.log` — perzistentní log na SD kartě (pokud je `/media/bootfs` připojen).
  - Každý řádek má časové razítko z `CLOCK_MONOTONIC` relativně ke startu `ev3_init` (formát `[   1.234] [INFO ] ...`).
- **Čištění příznaků z minulého startu**: Před spuštěním služeb `ev3_init` odstraní soubory `/var/run/bootlock_done`, `/var/run/boot_progress` a `/var/run/menu_ready`.

### 1.3 Parsování `EV3BOOT.INI` (`system/bootconfig/`)

Konfigurační soubor [system/bootconfig/EV3BOOT.INI](../../system/bootconfig/EV3BOOT.INI) je umístěn na FAT32 oddílu SD karty (`/media/bootfs/EV3BOOT.INI`), takže jej uživatel může snadno upravit i z PC bez nutnosti upravovat ext4 rootfs.

Funkce `load_boot_ini()` v `ev3_init.c` ignoruje prázdné řádky, komentáře (`#`, `;`) a sekce (`[`), ořezává mezery a porovnává klíče bez ohledu na velikost písmen (`strcasecmp`):

| Klíč | Výchozí v `ev3_init.c` | Výchozí v `EV3BOOT.INI` | Význam a zpracování |
| :--- | :--- | :--- | :--- |
| `MENU` | `/usr/bin/ev3menu` | `/usr/bin/ev3menu` | Cesta ke spustitelnému binárnímu souboru nebo skriptu GUI menu. Nemá záložní cíl — pokud selže, brick se bezpečně vypne. |
| `DEBUG` | `1` | `0` | `0` = produkční režim (potlačení `LOG_LEVEL_DEBUG` a periodického zápisu `dmesg` na SD kartu). `1` = zapne `g_verbose` a diagnostiku. |
| `WATCHDOG` | `0` | `1` | `1` = když `ev3menu` 60 s neobnoví `/var/run/menu_heartbeat`, `ev3_init` zastaví motory a menu restartuje. |
| `BOOTANI` | `0` | `0` | `1` = při načítání menu ukáže animaci (menu je pak o 0,4 s později); `0` = obrazovka zůstane do zobrazení menu prázdná. |
| `SHUTDOWNANI` | `0` | `0` | `1` = před vypnutím ukáže animaci (vypnutí trvá asi o 4 s déle); `0` = obrazovka zhasne a kostka se vypne hned, jak skončí programy. |
| `JVM_MEMORY` | `""` | `-Xmx32m` | Největší paměť pro objekty v Javě. |
| `JVM_OPTS` | `""` | *(prázdné)* | Další volby JVM. Žádná z vyzkoušených start nezrychlila. |

Hodnoty `JVM_MEMORY` a `JVM_OPTS` spojí `ev3_init` do proměnné prostředí **`EXTRA_JVM_OPTS`**, kterou následně čte nativní spouštěč `jrun`.

V souboru `EV3BOOT.INI` jsou dále zdokumentovány / používány klíče pro ostatní komponenty systému:
- `LOG=prod` — úroveň logování `ev3_init`: `quiet` (jen chyby), `prod` (varování a chyby), `info`, `debug`/`trace`. `DEBUG=1` má přednost a zapne vše.
- `CLASSES_JAR` — vlastní verze `bricked.jar`; relativní cesta platí od FAT oddílu. Předá se `jrun` přes `EXTRA_CLASSPATH`. Java pak nepoužije archiv tříd a startuje pomaleji.
- `DEV_PASSWORD` — heslo uživatele root pro SSH. Použije se jednou a ze souboru se smaže.

### 1.4 Rychlý start a animace

Kostka má jeden procesor a pomalou kartu. Proto se jako první a samotné spouští menu, služby až po něm. Nic na animaci nečeká.

1. Úplně první krok `ev3_init` je přednačtení menu z karty (`preload_menu()`). Karta čte, zatímco PID 1 připojuje oddíly.
2. `ev3_init` vytvoří zámek `/var/run/boot_anim.lock` a spustí `splash_thread()` s nízkou prioritou. Vlákno zapne displej (řadič na to potřebuje asi 0,3 s) a skládá z kostiček nápis **BRICKED** ([bricked_anim.h](../../system/native/include/bricked_anim.h)).
3. Souběžně se spouští menu. Ukazatel míří nejdřív k 60 %. Když je menu načtené z karty (`/var/run/boot_progress`), míří k 90 %, a když je připravené (`/var/run/menu_ready`), doběhne do konce.
4. Nápis se za 0,4 s složí do středu, zámek zmizí a objeví se menu. Služby se spouštějí už během toho, takže čas se neztrácí. Bez animace (`BOOTANI=0`) je menu vidět o těch 0,4 s dřív.

Když je v `MENU` jiný program než výchozí menu, spustí se nejdřív služby a až potom program. Může totiž hned potřebovat senzory.

**Časy startu** jsou v `/run/boot_times`, v `boot.log` na kartě a v `EV3REPORT.TXT`. Počítají se od spuštění jádra:

```text
  1.98 s  PID 1
  2.02 s  display on
  2.53 s  services started
  2.54 s  menu on the display
```

Čísla jsou z emulátoru, kostka je pomalejší. Časy jednotlivých ovladačů ukáže `dmesg` (volba `printk.time=1`).

**Prázdná obrazovka:** jádro má dva obrazové buffery a displej se zapíná s obsahem toho, který byl vynulovaný, tedy černý. `drm_fbdev_dma.c` proto na začátku vybílí oba.

### 1.5 Bateriový supervizor (`battery_supervisor_thread`)

Vlákno `battery_supervisor_thread` chrání akumulátor před podvybitím a hardware před nestabilitou DC/DC měniče. Typ baterie zjišťuje přes `ev3_c_battery_is_rechargeable()` (`libev3core`):

| Chemie baterie | Kritická hranice (`crit_mv`) | Poznámka |
| :--- | :--- | :--- |
| **Li-ion** (originální EV3 akumulátor 7,4 V) | **6 100 mV** (~3,05 V/článek) | Ochrana proti nevratnému poškození článků |
| **Alkalická / NiMH** (6× AA) | **5 400 mV** (0,90 V/článek) | Pod touto hranicí ztrácí DC/DC regulaci |

- **Interval měření**: každé **3 sekundy**.
- **Debounce proti špičkám motorů**: Pokles napětí musí trvat **3 po sobě jdoucí měření** (9 sekund), aby se odfiltrovaly krátkodobé poklesy při rozběhu motorů.
- **Akce při kritickém stavu**: Přehraje výstražný dvoutón (`440 Hz` na 200 ms, `330 Hz` na 400 ms) a pošle PID 1 signál `SIGUSR1`. Vypnutí pak provede hlavní vlákno, takže během něj znovu nespustí menu.

### 1.6 Spouštění služeb `/etc/init.d/` (`run_init_services`)

1. `discover_services()` prohledá `/etc/init.d/` a načte až `MAX_SERVICES` (64) skriptů odpovídajících masce `S<prio>*` (např. `S01devices`, `S30network.bg`). Skripty končící na `.bg` jsou označeny jako `is_daemon = true`.
2. Skripty se seřadí vzestupně podle číselné priority a abecedně podle názvu (`qsort`).
3. Služby se stejnou prioritou běží v rámci skupiny s posuvným oknem maximálně **`MAX_PARALLEL = 2`** popředních procesů současně:
   - Každá služba je spuštěna přes `fork()` + `execl("/bin/sh", "sh", path, "start", NULL)`, přičemž `stdout` a `stderr` jsou přesměrovány do `/tmp/logfile`.
   - Služby `.bg` se spustí a další na ně nečekají.
   - Popřední služby mají bezpečnostní limit **20 s** (`SERVICE_TIMEOUT_S`) — pokud skript zamrzne, `ev3_init` jej ukončí signálem `SIGKILL`, aby nezablokoval boot.

### 1.7 Spuštění GUI menu, dohled (Watchdog) a čisté vypnutí

- **Start GUI**: viz 1.4. Výstup menu se loguje do `/media/bootfs/menu.log`.
- **Smyčka supervizoru (`supervise_menu`)**: PID 1 průběžně sklízí (`waitpid(-1, ...)`) všechny osiřelé procesy a sleduje PID menu:
  - Pokud menu skončí s návratovým kódem `127` za méně než 2 s (binárka neexistuje / nelze spustit), systém se vypne.
  - Pokud existuje `/var/run/menuexit` nebo byl vyžádán shutdown, supervizor skončí.
  - Při pádu menu se počítá `restart_count` (při běhu > 30 s se nuluje). Při > 1 pádu čeká 1 s, při > 5 pádech za sebou zařadí 10s pauzu (cooldown) a pokračuje v restartování.
- **Signály a `do_shutdown()`**:
  - Handlery signálů jsou *async-signal-safe* (nastavují pouze `volatile sig_atomic_t` bez `SA_RESTART`, aby `waitpid` okamžitě vrátil `EINTR`):
    - `SIGUSR1`, `SIGUSR2`, `SIGPWR` → vypnutí (`poweroff`)
    - `SIGINT`, `SIGTERM` → restart (`reboot`)
  - `do_shutdown(reboot_mode)` volá jen hlavní vlákno:
    1. `terminate_children(3000)`: pošle `SIGTERM` všem procesům (`kill(-1, SIGTERM)`), čeká až **3 000 ms** (`SHUTDOWN_GRACE_MS`), poté pošle `SIGKILL` a čeká až **500 ms** (`SHUTDOWN_KILL_MS`).
    2. Nouzově zastaví všechny motory (porty 4–7, režim Coast). LED blikají od začátku vypínání (červená, při restartu oranžová).
    3. Zapíše finální `dmesg` do `/media/bootfs/dmesg.log` a zavolá `sync()`.
    4. Smaže displej, nebo při `SHUTDOWNANI=1` spustí grafickou utilitu `/usr/bin/shutdown` s přepínačem `-r` nebo `-h`.
    5. Zavře `/media/bootfs/boot.log`, odpojí `/media/bootfs` (`umount` s nouzovým `MNT_DETACH`) a zavolá jaderné `reboot(RB_AUTOBOOT)` nebo `reboot(RB_POWER_OFF)`.

---

## 2. Nativní utility (`system/native/`) a `startmenu`

Sada nativních nástrojů v [system/native/Makefile](../../system/native/Makefile) je křížově kompilována pomocí `arm-linux-gnueabi-gcc` (`-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O2 -std=gnu99`) a staticky linkována s `libev3core.a` do `build/bin/`.

### 2.1 `shutdown` (`ev3shutdown.c`)

Utilita [system/native/src/ev3shutdown.c](../../system/native/src/ev3shutdown.c) zajišťuje grafickou animaci při vypínání a restartu:

- **Režimy**: Výchozí je vypnutí (`-h`, `halt`, `poweroff`); restart se volí argumentem `-r`, `reboot`, `--reboot` nebo názvem binárky obsahujícím `reboot`.
- **LED signalizace**: při restartu bliká oranžová, při vypnutí červená.
- **Animace**: Otevře `/dev/fb0` (`lcd_open()`) a spustí `anim_shutdown_sequence()` (rozbalení kostek ze středu, naplnění a 900ms vyprázdnění ukazatele, pád kostiček dolů mimo displej).
- **Ukončení**: Animaci ukazuje, jen když ho spustí PID 1, který potom odpojí kartu a vypne kostku. Příkaz `shutdown` z konzole pouze pošle PID 1 signál, takže i tehdy se programy ukončí a karta odpojí správně.

### 2.2 `jrun` (`ev3jrun.c`)

[system/native/src/ev3jrun.c](../../system/native/src/ev3jrun.c) spouští programy v Javě. Přečte z jaru hlavní třídu a spustí JVM:

```text
java [EXTRA_JVM_OPTS] -Xbootclasspath/a:<bricked.jar> -classpath <program> <hlavní třída> <argumenty>
```

### 2.3 Kreslení (`lcd.c`)

`lcd.c` kreslí animace do `/dev/fb0`, ať má 32 bitů na bod (DRM, `XRGB8888`), nebo jeden (starší fbdev). Na displej posílá jen řádky, které se změnily.

### 2.4 Skript `startmenu` (`rootfs_overlay/home/root/bricked/bin/startmenu`)

Spouštěcí skript [rootfs_overlay/home/root/bricked/bin/startmenu](../../rootfs_overlay/home/root/bricked/bin/startmenu) zůstal pro starší `EV3BOOT.INI`. Nový `EV3BOOT.INI` spouští `/usr/bin/ev3menu` přímo:

1. Načte `/etc/default/bricked` (nastavuje `BRICKED_HOME`) a připojí `/dev/mmcblk0p1` na `/media/bootfs`.
2. Nahradí se programem `/usr/bin/ev3menu`.

---

## 3. Modulární init skripty (`rootfs_overlay/etc/init.d/`)

Skripty jsou spouštěny démonem `ev3_init` v pořadí podle číselné priority. Přípona `.bg` znamená spuštění na pozadí bez blokování bootu.

### 3.1 `S01devices` — Zařízení, UART senzory, zram0 swap a CPUFreq

Skript [rootfs_overlay/etc/init.d/S01devices](../../rootfs_overlay/etc/init.d/S01devices) připravuje základní hardwarové a paměťové prostředí:

- **Adresáře a práva**: Vytvoří `/dev/input`, `/dev/pts`, `/dev/shm`, `/media/bootfs`, `/var/run`, `/var/log`, `/tmp`, `/var/run/dbus`, `/var/lib/dbus` a symlink `/run -> /var/run`. Nastaví práva `a+rw` pro `/dev/input`, `/dev/snd`, `/dev/fb0` a `1777` pro `/tmp`. Vytvoří symlinky v `/dev/input/by-path/` pro tlačítka (`event1` -> `platform-gpio-keys.0-event`, `platform-gpio_keys-event`) a zvuk (`event0` -> `platform-sound-event`).
- **UART senzory (`ev3-uart-ld`)**: Pokud existuje `/usr/bin/ev3-uart-ld`, spustí jej na pozadí. Démon automaticky připojuje linkovou disciplínu jádra `N_LEGOEV3` (číslo `29`) na UART porty senzorů.
- **Boot oddíl**: Zajistí připojení `/dev/mmcblk0p1` do `/media/bootfs` (`vfat`, `rw,umask=000,noatime,errors=continue`).
- **Komprimovaný swap v RAM (`zram0`)**: Pro prevenci OOM (Out-Of-Memory) na 64 MiB EV3 RAM zavede modul `zram` a nastaví:
  - Kompresní algoritmus: **`lzo-rle`** (`/sys/block/zram0/comp_algorithm`)
  - Velikost disku: **`25165824` B (24 MiB)** (`/sys/block/zram0/disksize`)
  - Inicializace a aktivace: `mkswap /dev/zram0 && swapon /dev/zram0`
  - Parametry jádra (`sysctl`): **`vm.swappiness=80`** (agresivnější odkládání neaktivních stránek do komprimovaného zramu) a **`vm.vfs_cache_pressure=150`** (rychlejší uvolňování inode/dentry cache ve prospěch aplikací).
- **Frekvenční škálování CPU**: Zavede moduly `cpufreq-dt`, `cpufreq_ondemand` a `cpufreq_performance` a nastaví regulátor **`ondemand`** (se záložním `performance`).

### 3.2 `S90resize.bg` — Rozšíření oddílu při prvním startu (na pozadí)

Skript [rootfs_overlay/etc/init.d/S90resize.bg](../../rootfs_overlay/etc/init.d/S90resize.bg) při prvním spuštění (pokud neexistuje příznakový soubor `/media/bootfs/.resized` a existuje `/dev/mmcblk0`) roztáhne druhý oddíl (`/dev/mmcblk0p2`) na celou zbývající kapacitu SD karty:

1. Spustí nativní nástroj `ev3growfs` (`system/native/src/ev3growfs.c`), takže image nepotřebuje `sfdisk` ani `resize2fs`.
2. Ten upraví velikost oddílu v MBR a jádru ji oznámí přes `BLKPG_RESIZE_PARTITION` (funguje i na připojeném oddílu, na rozdíl od `partprobe`).
3. Online zvětší ext4 přes `EXT4_IOC_RESIZE_FS`.
4. Jen při úspěchu vytvoří `/media/bootfs/.resized`. Po chybě se pokus zopakuje při dalším startu.

### 3.3 `S30network.bg` — Síť

Skript [rootfs_overlay/etc/init.d/S30network.bg](../../rootfs_overlay/etc/init.d/S30network.bg) spouští na pozadí službu `ev3netd`, která se stará o USB, Wi-Fi, Bluetooth i SSH. Po pádu ji spustí znovu. Podrobnosti jsou v [kapitole 04](./04-sit-bluetooth-a-usb.md).

### 3.4 `S31link.bg` — Programy z počítače

Skript [rootfs_overlay/etc/init.d/S31link.bg](../../rootfs_overlay/etc/init.d/S31link.bg) spouští službu `ev3link`, přes kterou nahrává a spouští programy příkaz `ev3`, VS Code a IntelliJ IDEA. Čeká 3 sekundy, aby nezdržovala start menu. Návod je v [kapitole 11](./11-pocitac-a-ide.md).

---

## 4. Systémoví uživatelé a skupiny

Konfigurace identit je minimalistická a je definována v [rootfs_overlay/etc/passwd](../../rootfs_overlay/etc/passwd) a [rootfs_overlay/etc/group](../../rootfs_overlay/etc/group).

### 4.1 Uživatelé (`/etc/passwd`)

| Uživatel | UID | GID | Popis | Domovský adresář | Shell |
| :--- | :---: | :---: | :--- | :--- | :--- |
| `root` | 0 | 0 | Správce systému a GUI menu | `/home/root` | `/bin/sh` |
| `daemon` | 1 | 1 | Systémoví démoni | `/usr/sbin` | `/bin/sh` |
| `bin` | 2 | 2 | Vlastnictví systémových binárek | `/bin` | `/bin/sh` |
| `sys` | 3 | 3 | Systémové soubory a zařízení | `/dev` | `/bin/sh` |
| **`messagebus`** | **100** | **101** | **Systémová sběrnice D-Bus** | `/var/run/dbus` | `/bin/false` |
| `nobody` | 65534 | 65534 | Neprivilegovaný účet | `/nonexistent` | `/bin/false` |

### 4.2 Skupiny (`/etc/group`)

| Skupina | GID | Účel |
| :--- | :---: | :--- |
| `root` | 0 | Administrátorská skupina |
| `daemon` | 1 | Skupina pro démony |
| `bin` | 2 | Systémové spustitelné soubory |
| `sys` | 3 | Systémová zařízení |
| `adm` | 4 | Čtení systémových logů |
| `tty` | 5 | Terminálová zařízení |
| `disk` | 6 | Bloková zařízení |
| `dialout` | 20 | Sériové porty (UART) |
| `audio` | 29 | Zvuková zařízení (`/dev/snd`) |
| `input` | 100 | Vstupní zařízení (`/dev/input`) |
| **`messagebus`** | **101** | **Primární skupina démona D-Bus** |
| `nogroup` | 65534 | Neprivilegovaná skupina pro `nobody` |

> **Význam účtu `messagebus` (UID 100 / GID 101):** Konfigurace systémové sběrnice v [rootfs_overlay/etc/dbus-1/system.conf](../../rootfs_overlay/etc/dbus-1/system.conf) obsahuje direktivu `<user>messagebus</user>`. Po otevření socketu `/var/run/dbus/system_bus_socket` proto `dbus-daemon --system` shodí oprávnění `root` a běží pod neprivilegovaným uživatelem `messagebus`. Bez existence tohoto uživatele a skupiny v `/etc/passwd` a `/etc/group` by D-Bus selhal při startu, což by následně znemožnilo inicializaci Bluetooth démona `bluetoothd`.
