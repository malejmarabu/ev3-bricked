# 05 — `ev3menu` a uživatelské rozhraní (UI)

Uživatelské rozhraní systému `ev3-bricked` zajišťuje nativní C++20 aplikace `ev3menu` (`system/ev3-menu/`), která běží nad knihovnou `libev3core` a vykresluje přímo do monochromatického framebufferu EV3 (`/dev/fb0`, rozlišení `178 × 128` px, 1 bit/pixel).

---

## 1. Architektura `ev3menu` (`system/ev3-menu/`)

### 1.1 Sestavení a závislosti (`CMakeLists.txt`)
- Standard jazyka: **C++20** (`CMAKE_CXX_STANDARD 20`).
- Optimalizace pro ARM926EJ-S (EV3): `-O3 -march=armv5te -mtune=arm926ej-s -fPIC -Wall -Wextra`.
- `libev3core` a `libstdc++` jsou součástí programu. Z karty se tak při startu čte méně než polovina dat.
- Konfigurace je uložena v `/etc/ev3menu.conf` a spravována strukturou `ev3menu::MenuConfig` (`include/Config.hpp`).

### 1.2 Hlavní smyčka událostí (`src/main.cpp`)
Vstupní bod `main()` zapne displej (`ev3::Display`), vytvoří instanci `ev3menu::Canvas` a do `ScreenManager` vloží kořenovou obrazovku `HomeScreen`.

#### Boot handshake se splash animací
1. `display.signal_menu_ready()` oznámí procesu PID 1, že je `ev3menu` načteno v paměti.
2. Animace se za 0,4 s zavře a smaže zámek `/var/run/boot_anim.lock`. Menu na to čeká nejvýš 2 sekundy a vykreslí se.
3. Až potom zazní úvodní pípnutí (`ev3::Sound::beep(1)`), LED se nastaví na zelenou (`LedColor::Green`).

#### Stavový automat kláves (press / hold / release & repeat suppression)
Smyčka dotazuje `btn_pad.pressed_mask()` s periodou `20 ms`:
- **Nový stisk (`mask != last_mask`)**:
  - Pokud předchozí držená klávesa (`held_key`) nebyla spotřebována (`!sm.is_held_key_consumed()`), zavolá se `sm.on_key_release(held_key)`.
  - Resetuje se `press_start_time`, `last_repeat_time` a `last_user_activity`.
  - Pokud je `sm.is_held_key_consumed()` aktivní (např. po podržení `Escape` v `RunnerScreen` nebo 500ms podržení `Enter` v `HardwareScreen`), čeká se na uvolnění všech tlačítek před přijetím nových stisků.
  - Pokud je obrazovka uspaná (`is_sleeping`), první stisk ji pouze probudí a akce klávesy se neprovede (prevence nechtěné volby naslepo).
  - **Potlačení zvuku kliknutí při běžícím programu**: Zvuk kliknutí (`trigger_key_click(sm.config().vol)` — tón 1100 Hz po dobu 25 ms v samostatném `audio_worker` vlákně, aby nedocházelo ke spawnování vlákna při každém stisku) se přehraje pouze tehdy, když `sm.config().click == true` a **zároveň** `!prog_active`, kde `prog_active = (scr_now && scr_now->is_running_program()) || sm.is_lcd_suspended()`. Běžící uživatelský program tak není rušen klikáním menu.
- **Držení klávesy (`mask == last_mask && held_key != Key::None`)**:
  - Vypočítá se `hold_ms` a zavolá `sm.on_key_hold(held_key, hold_ms)`.
  - **Potlačení opakování pro `Enter` a `Escape`**: Auto-repeat (`INITIAL_REPEAT_DELAY = 400 ms`, `REPEAT_INTERVAL = 80 ms`) se spouští **výhradně** pro směrové klávesy (`Up`, `Down`, `Left`, `Right`). Klávesy `Enter` a `Escape` se nikdy automaticky neopakují jako navigační klepnutí.
- **Uvolnění všech kláves (`mask == 0`)**:
  - Vyvolá `sm.on_key_release(held_key)`, vynuluje stav, zavolá `sm.clear_held_key_consumed()` a u otevřeného choice modalu zruší příznak `set_choice_modal_ignore_first_enter(false)`.

#### Časování překreslování a správa napájení
- Periodický tick běží každých `80 ms` (pokud aktivní obrazovka vrací `needs_periodic_redraw() == true`) nebo `200 ms`.
- **Spánek LCD (`sleep`)**: Po uplynutí `30 s`, `1 min` nebo `5 min` nečinnosti (a pokud `!sm.is_lcd_suspended()`) se displej vymaže (`ev3::Display::update()` s prázdným obrazem). I během spánku se volá `sm.tick()`, aby např. `RunnerScreen` průběžně vyprazdňoval rouru výstupu potomka.
- **Automatické vypnutí (`auto_off`)**: Po `15 min`, `30 min` nebo `1 hr` nečinnosti vyvolá `poweroff`, avšak nikdy neběží, pokud je aktivní program (`prog_running`) nebo grafická aplikace (`sm.is_lcd_suspended()`).
- **Ochrana `/dev/fb0` před přepisem**: Těsně před voláním `sm.draw(canvas)` a `ev3::Display::show(...)` smyčka znovu ověří `s->is_running_program()` a `!sm.is_lcd_suspended()`, aby menu nikdy nepřepsalo framebuffer grafického programu.

---

## 2. `Canvas` (`include/Canvas.hpp`, `src/Canvas.cpp`)

`Canvas` reprezentuje 1bitový softwarový framebuffer v paměti:
- Rozměry: `LCD_WIDTH = 178`, `LCD_HEIGHT = 128`, `LCD_STRIDE = 24` bajtů na řádek (32bitově zarovnaný 1bitový řádek), celková velikost `LCD_BUFFER_SIZE = 3072` bajtů (`alignas(8) std::array<uint8_t, 3072>`).
- **Inverze**: `set_inverted(bool)` a `invert()` přepínají zobrazení (XOR `0xFF` nad celým bufferem), případně `invert_rect(x, y, w, h)` pro výřez.
- **Grafická primitiva**: `px()`, `rect()`, `stroke_rect()`, `round_rect()`, `fill_round_rect()`. Hromadné operace nad obdélníky využívají šablonu `for_each_rect_byte()`, která zapisuje celé bajty pomocí `std::memset` a okrajové bity pomocí předpočítaných masek.
- **Font 5×7 a Unicode**: `FONT5X7_ASCII` (znaky 32–126) je v `constexpr` době překladu transponován do řádkových bitových masek. Podporovány jsou i vybrané UTF-8 znaky (`°`, `·`, `²`, `—`, `…`, `‹`, `›`, `▶`, `✓`). Při překročení `max_w` vykreslí `text()` na konci výpustku (`…`).
- **Ikony (`icon7`) a signál (`signal_bars`)**: Sada 23 vestavěných 7×7 px ikon (`wifi`, `bt`, `usb`, `lock`, `folder`, `file`, `exec`, `chip`, `proc`, `gear`, `power`, `reboot`, `close`, `shift`, `sound`, `info`, `link`, `batt`, `edit`, `screen`, `disk`, `scan`, `led`) a 4úrovňový indikátor Wi-Fi signálu.

---

## 3. `ScreenManager` (`include/ScreenManager.hpp`, `src/ScreenManager.cpp`)

Singleton `ScreenManager` spravuje zásobník obrazovek (`std::vector<std::unique_ptr<Screen>> stack_`), konfiguraci `MenuConfig`, horní stavový řádek a modální dialogy.

### 3.1 Horní stavový řádek (`y = 0..10`)
Obnovuje se každou `1 s` v `refresh_status_bar()`:
- **Vlevo — IP adresa**: Stav sítě posílá služba `ev3netd` přes `NetMonitor` (vlastní vlákno, menu na síť nikdy nečeká).
- **Vpravo — Stavové ikony a baterie** (pokud není aktivní toast):
  - **Wi-Fi (`wifi`)**: Zobrazí se, když je kostka připojená.
  - **Bluetooth (`bt`)**: Zobrazí se, když je Bluetooth zapnuté.
  - **USB (`usb`)**: Zobrazí se, když kostka komunikuje s počítačem.
  - **Baterie**: Čte `ev3::Battery::millivolts()` a `percentage()`, vykreslí 11×7 px symbol baterie s proporční výplní a text v `%` nebo `V` (podle `config_.batt_unit`).
- **Toast notifikace (`toast(msg, duration_ms = 1800)`)**: Dočasně nahradí pravou část stavového řádku zaobleným inverzním štítkem.

### 3.2 Modální dialogy
Všechny modály používají jednotný neprůhledný rámeček `draw_flat_modal_frame` (vymaže pozadí, vykreslí vnější i vnitřní `round_rect` s 2px rozestupem):
1. **Confirm dialog (`open_confirm`)**: Rozměr `146 × 62` px, text dotazu a tlačítka `Yes` / `No` (přepínání `Left`/`Right`, výchozí `No`).
2. **Power modal (`open_power_modal`)**: Rozměr `122 × 66` px, otevírá se stiskem `Escape` na `HomeScreen`. Nabízí 3 položky: `Power Off` (`poweroff &`), `Reboot` (`reboot &`), `Cancel` (výchozí výběr `sel = 2`).
3. **Choice modal (`open_choice_modal`)**: Univerzální výběrový seznam pro položky typu `ItemKind::Choice` nebo výběr režimu senzoru:
   - Šířka `122` px, výška až `114` px (`row_h = 18` px, max. 5 viditelných položek bez scrollování).
   - U aktuálně zvolené hodnoty zobrazuje ikonu `exec`.
   - Pokud je položek více než `max_vis`, vykresluje **horní a dolní scrollovací šipky** (uprostřed rámečku, 4 px vysoké trojúhelníky) a **tečkovaný scrollbar** vpravo (`px` každé 2 px + zaoblený posuvník).
   - Příznak `choice_ignore_first_enter_` brání nechtěnému okamžitému potvrzení volby, pokud byl modal otevřen dlouhým podržením `Enter`.

---

## 4. `ListScreen` (`include/ListScreen.hpp`, `src/ListScreen.cpp`)

Základní třída pro všechny seznamové obrazovky (`HomeScreen`, `FileBrowserScreen`, `HardwareScreen`, `NetworkScreen`, `SettingsScreen`, atd.):
- Vykresluje záhlaví s indikátorem `<` a oddělovací čárou na `y = 23` (pokud `!is_home_`).
- Řádky mají výšku `row_h = 14` px (`vis_rows = 7` pro podmenu, `8` pro home).
- Podporuje všechny typy položek `ItemKind` (`MenuItem.hpp`):
  - `Nav` — navigace do podmenu (vpravo `>`).
  - `Action` — spuštění lambda akce při stisku `Enter`.
  - `Toggle` — přepínač `ON`/`OFF` vykreslený jako zaoblený posuvník (`16 × 9` px).
  - `Choice` — vpravo zaoblený štítek s aktuální hodnotou; `Left`/`Right` cykluje možnosti, `Enter` otevírá `Choice modal`.
  - `Slider` — grafický ukazatel průběhu (`24 × 5` px) a číselná hodnota s jednotkou; `Left`/`Right` mění hodnotu o `step`.
  - `Info` — pouze pro čtení.
- Při přetečení seznamu vykresluje na `x = 174` horní/dolní šipku a tečkovaný scrollbar.

---

## 5. Přehled obrazovek (`include/screens/`, `src/screens/`)

### 5.1 `HomeScreen`, `ProgramsScreen`, `ProcessesScreen`, `ProcessDetailScreen` (`HomeScreen.hpp/cpp`)
- **`HomeScreen`**: Hlavní menu se centrovaným nadpisem `"Main Menu"` a 6 položkami (`Programs`, `File Browser`, `Port View`, `Network`, `Processes`, `Settings`). Stisk `Escape` otevírá Power modal.
- **`ProgramsScreen`**: Prohledává `/home/root/bricked/programs` a `/home/root` a vypisuje spustitelné soubory (`.jar`, `.sh` nebo soubory s `exec` bitem). Spuštění otevírá `RunnerScreen`.
- **`ProcessesScreen` & `ProcessDetailScreen`**: Čte `/proc` (stav, `utime + stime` pro výpočet CPU %, `statm` pro RSS paměť, `Uid` přes `getpwuid`). V detailu procesu umožňuje poslat `SIGTERM` nebo (po potvrzení) `SIGKILL`.

### 5.2 `FileBrowserScreen` (`FileBrowserScreen.hpp/cpp`)
- Výchozí kořen `/` (`default_root()`), řadí složky před soubory, skrývá položky začínající `.` a zobrazuje formátované velikosti (`B`, `K`, `M`).
- Spustitelné soubory (`.jar`, `.sh` nebo s `exec` oprávněním) označuje ikonou `exec`.
- **Kontextové menu souboru**: Po stisku `Enter` na souboru otevře vlastní modální okno (`126` px široké, max. 5 viditelných položek se scroll šipkami a tečkovaným scrollbarem) s akcemi:
  - `Run` (pouze u spustitelných souborů → `RunnerScreen`)
  - `View` (`ViewerScreen`)
  - `Copy` / `Cut (Move)` — uloží zdroj do statické schránky `clipboard_`; v cílové složce se pak nahoře zobrazí akce `Paste: <soubor>` / `Move: <soubor>` a `Cancel paste`. Kopírování/přesun i mazání běží na pozadí ve vlákně (`std::thread`) a stav předává přes `SharedState` + `on_tick()`. Při kopírování do stejné složky automaticky generuje název `<stem>_copy<ext>`. Když v cíli soubor stejného jména už je, zeptá se, jestli ho nahradit. Složku nejde vložit do ní samé.
  - `Delete` — vyžádá potvrzení přes `open_confirm()` a smaže soubor.

### 5.3 `HardwareScreen` — Port View (`HardwareScreen.hpp/cpp`)
- Zobrazuje 4 výstupní porty (`A`–`D`, objekty `ev3::Motor`) s aktuálním úhlem tachometru (`°`) a 4 vstupní porty (`S1`–`S4`, objekty `ev3::Sensor`) s detekovaným typem, režimem a hodnotou.
- **Re-probe & refresh**: Porty se znovu detekují každých `1200 ms`, hodnoty se obnovují každých `200 ms`.
- **Plynulý jog motorů**: Držení `Left` nebo `Right` na vybraném motoru volá `run_direct(-35)` / `run_direct(35)`. Pokud do `250 ms` nepřijde opakování nebo uživatel klávesu uvolní (`on_key_release`), motor se zastaví (`Stop::Brake`). `Enter` na motoru vynuluje tachometr (`reset_position(0)`).
- **500ms podržení `Enter` na senzoru → Mode Modal**:
  - Krátké klepnutí `Enter` na gyroskopu spustí kalibraci v pozadí (`GYRO-RATE` → `150 ms` → `GYRO-ANG`).
  - Podržení `Enter` po dobu `>= 500 ms` (`on_key_hold`) spotřebuje drženou klávesu (`consume_held_key()`), načte podporované režimy senzoru (`modes()`, s odfiltrováním kalibračních režimů `*CAL*`), převede je na přívětivé názvy (`friendly_mode_name`) a otevře `Choice modal` s `set_choice_modal_ignore_first_enter(true)`.

### 5.4 `RunnerScreen` (`RunnerScreen.hpp/cpp`)
- Spouští vybraný program v novém procesu (`fork()` + `setpgid(0, 0)`) s přesměrovaným `stdout` a `stderr` do neblokující roury (`pipe_fd_`).
- **Rozlišení spouštění podle přípony**:
  - `.py` → `python3 -u <cesta>`, nebo `micropython <cesta>`, když ho jmenuje první řádek `#!`
  - `.sh` → `sh <cesta>`
  - `.jar` → `/home/root/bricked/bin/jrun -jar <cesta>`
  - ostatní → přímé `execvp`
- **Popup `"Starting..."` a handoff `/dev/fb0` pomocí FNV-1a hashe**:
  - Během startu (min. `450 ms`, nebo dokud nezačne výstup) vykresluje animovaný 8bodový spinner `"Starting..."`.
  - V `poll_output()` kontroluje `/proc/<pid>/fd` na otevřený deskriptor `fb0` nebo `dri/card`. Jakmile potomek deskriptor otevře **a zároveň** se FNV-1a hash obsahu `/dev/fb0` (`ScreenManager::read_fb0_hash()`) liší od `last_fb_hash()`, nastaví se `is_graphics_ = true` a `ScreenManager::set_lcd_suspended(true)`. Tím spinner animuje až do chvíle, kdy Java/C++ program vykreslí svůj první snímek.
- **Ukončení podržením `Back`**: na spodním okraji se ukáže průběh. Po `1000 ms` dostane program `SIGINT`, po `3000 ms` ho menu ukončí (`SIGTERM`, po 300 ms `SIGKILL`) a vrátí se s hlášením `Program stopped`.
- **Bezpečnostní úklid (`cleanup_hardware()`)**: Při ukončení procesu (i v destruktoru) ukončí i procesy, které program nechal běžet na pozadí, zastaví zvuk, vrátí motory do výchozího stavu (`Motor::reset()`), nastaví LED podle nastavení menu a projde `/sys/class/lego-port/*`: každý vstupní port (`:in`), který zůstal v jiném režimu než `auto` (např. `ev3-analog`, `nxt-i2c`, `raw`), přepne zpět na `auto`.

### 5.5 `SettingsScreen` (`SettingsScreen.hpp/cpp`) & `NetworkScreen` (`NetworkScreen.hpp/cpp`)
- **`SettingsScreen`**: `Sleep After`, `Invert Colors`, podmenu `Audio & LED` (`AudioLedScreen` — hlasitost, klikání kláves, barva/trigger LED, testovací pípnutí), `Power & CPU` (`PowerCpuScreen` — napětí/proud baterie, teplota, frekvence CPU, výběr `scaling_governor`, `Auto Poweroff`), `Storage` (`StorageScreen` — velikost SD, RAM, `/tmp`, `sync`, `/forcefsck`, čištění rotovaných logů v `/var/log`), `System Info` (`SystemInfoScreen` — jádro, paměť, load, uptime, brána, DNS, `KernelModulesScreen`, `dmesg` přes `klogctl` v `ViewerScreen`, uložení zprávy `EV3REPORT.TXT` na kartu) a `Reset Defaults`.
- **`NetworkScreen`**: Wi-Fi, Bluetooth, USB, vzdálený přístup (SSH), IP adresa, jméno kostky a rozhraní. Vše přes službu `ev3netd`, viz [kapitola 04](./04-sit-bluetooth-a-usb.md). Žádost o párování se ukáže nad jakoukoli obrazovkou a předvybraná je odpověď `Yes`. Wi-Fi a Bluetooth se prohledávají samy na pozadí, značí to ikona vpravo nahoře. Když se seznam změní, výběr zůstane na stejné položce.
- **Hlášení**: nadpis obrazovky se nikdy nemění. Krátké zprávy jsou ve stavovém řádku (`toast`), delší a všechny chyby v okně s tlačítkem `OK` (`message`). Běžící práci ukazuje okno se třemi čtverečky (`show_activity`), `Back` ho schová a práce běží dál. Hledání na pozadí chyby nehlásí.

### 5.6 `ViewerScreen` (`ViewerScreen.hpp/cpp`)
- Prohlížeč textových souborů a logů (`RO` štítek vpravo nahoře) s číslováním řádků v levém sloupci (`kGutterX = 19`), až 500 načtených řádků, nahrazením tabulátorů dvěma mezerami, vertikálním scrollbarem a horizontálním posuvem (`Left`/`Right` po 4 znacích). Dolní lišta ukazuje `L<řádek>/<celkem>`, horizontální posun `+<col>c` a velikost souboru.

### 5.7 `EditorScreen` (`EditorScreen.hpp/cpp`)
- Duální editor pro zadávání textových řetězců a IPv4 adres:
  - **Textový režim (`Mode::Text`)**: Virtuální QWERTY klávesnice se 3 rozloženími (`Lower`, `Upper`, `Symbols`), 5 řádky kláves (`SH`, `SYM`/`ABC`, `SPACE`, `DEL`, `OK`) a podporou maskování hesla (`*`).
  - **IP režim (`Mode::Ip`)**: 12 individuálně editovatelných číslic ve 4 oktetech s omezením první číslice oktetu na `0..2` a ořezem oktetu na `0..255`.
