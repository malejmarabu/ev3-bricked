# Dokumentace BRICKED EV3 OS

> Tyto české texty jsou původní verze. Anglická dokumentace v [../README.md](../README.md) je hlavní a udržovaná; obsahuje opravy, které v českých kopiích nejsou.

Kompletní technická dokumentace operačního systému **BRICKED EV3 OS** pro **LEGO MINDSTORMS EV3** (TI AM1808 / ARM926EJ-S, 64 MiB RAM, Linux 7.3.1, vlastní PID 1 `ev3_init`, C++20 `ev3menu` a společné API pro C++, Python, MicroPython a Javu).

## Přehled kapitol

| # | Dokument | Obsah |
|---|---|---|
| 1 | [01-architektura-a-build.md](./01-architektura-a-build.md) | Celková architektura OS, struktura repozitáře, `Makefile`, `build.sh`, inkrementální `.stamps` (`FORCE=1`), `check_rootfs_libs.sh`, `boot.cmd` a tvorba 512 MiB SD image |
| 2 | [02-kernel-dts-a-firmware.md](./02-kernel-dts-a-firmware.md) | Konfigurace Linux 7.3.1 (optimalizace pro 64 MiB RAM), Device Tree (`da850-lego-ev3.dts`), LEGO ovladače (`ev3_ports_in.c`, `ev3-uart-ld.c`), oprava USB `musb_gadget.c` a PRU1 firmware (`ev3-pru1.fw`) |
| 3 | [03-init-sluzby-a-pamet.md](./03-init-sluzby-a-pamet.md) | Vlastní PID 1 `ev3_init`, `EV3BOOT.INI`, boot animace, battery supervisor, `/etc/init.d/` služby (`S01devices` se 24 MiB `zram0` swapem, `S90resize.bg`, `S30network.bg`), uživatelé (`messagebus`) |
| 4 | [04-sit-bluetooth-a-usb.md](./04-sit-bluetooth-a-usb.md) | Jak kostku připojit (USB, Wi-Fi, Bluetooth), služba `ev3netd`, příkaz `ev3net`, SSH, `ev3.local` a síť z programu |
| 5 | [05-ev3menu-a-ui.md](./05-ev3menu-a-ui.md) | C++20 GUI `ev3menu`: smyčka `main.cpp`, `Canvas` (`178×128`), `ScreenManager` (modály a scroll šipky), `HomeScreen`, `FileBrowserScreen`, `HardwareScreen`, `RunnerScreen` (hash `/dev/fb0` pro animovaný `Starting...` spinner + reset portů do `auto`) |
| 6 | [06-programovani.md](./06-programovani.md) | Přehled společného API, `ev3ctl`, regulace motorů a testy |
| 7 | [07-python.md](./07-python.md) | Průvodce pro Python a MicroPython |
| 8 | [08-java.md](./08-java.md) | Průvodce pro Javu |
| 9 | [09-cpp.md](./09-cpp.md) | Průvodce pro C++ |
| 10 | [10-c.md](./10-c.md) | Průvodce pro C a napojení dalšího jazyka |
| 11 | [11-pocitac-a-ide.md](./11-pocitac-a-ide.md) | Příkaz `ev3`, VS Code a IntelliJ IDEA: nahrávání a spouštění z počítače |
| 12 | [12-vydani.md](./12-vydani.md) | Zveřejnění na GitHubu a v obchodech VS Code a JetBrains |
| 13 | [13-android.md](./13-android.md) | Aplikace pro telefon: řízení vozítka, programy a displej |

Celou dokumentaci jako web, včetně popisu všech tříd a funkcí, vytvoří `make docs`. Začíná stránkou `output/docs/index.html`.

## Rychlý start buildu

```bash
# Inkrementální build (přeskočí nezměněné komponenty dle build/.stamps/)
sudo make all

# Vynucený kompletní rebuild od nuly
sudo make all FORCE=1
```

Výsledný obraz SD karty se uloží do `output/bricked-ev3-os.img`.
