# 05 — `ev3menu` and the user interface (UI)

The user interface of the `ev3-bricked` system is provided by the native C++20 application `ev3menu` (`system/ev3-menu/`), which runs on top of the `libev3core` library and draws directly into the monochromatic EV3 framebuffer (`/dev/fb0`, resolution `178 × 128` px, 1 bit/pixel).

---

## 1. Architecture of `ev3menu` (`system/ev3-menu/`)

### 1.1 Build and dependencies (`CMakeLists.txt`)
- Language standard: **C++20** (`CMAKE_CXX_STANDARD 20`).
- Optimisation for ARM926EJ-S (EV3): `-O3 -march=armv5te -mtune=arm926ej-s -fPIC -Wall -Wextra`.
- `libev3core` and `libstdc++` are part of the program. Less than half the data is therefore read from the card at startup.
- The configuration is stored in `/etc/ev3menu.conf` and managed by the `ev3menu::MenuConfig` structure (`include/Config.hpp`).

### 1.2 Main event loop (`src/main.cpp`)
The `main()` entry point turns on the display (`ev3::Display`), creates an `ev3menu::Canvas` instance and puts the root `HomeScreen` screen into `ScreenManager`.

#### Boot handshake with the splash animation
1. `main()` writes `/var/run/menu_ready` to tell PID 1 that `ev3menu` is loaded in memory (it also writes `/var/run/boot_progress` right at the start).
2. It waits at most 2 seconds for the splash to remove the lock `/var/run/boot_anim.lock` (the animation closes in 0.4 s), and then draws.
3. Only then do the initial settings apply and the beep plays: `apply_audio_led(config)` and `apply_governor(config.gov)` set the LED colour (`Green` by default) and the governor, and `ev3::Sound::play_tone(440, 100, -1, false)` plays the intro tone.

#### Key state machine (press / hold / release & repeat suppression)
Keys arrive through `ev3::Buttons::on_event(on_button)`, which wakes the loop through a condition variable. The loop obtains the mask as `ev3::Buttons::mask() | take_pressed()`; while a key is held it wakes at least every 20 ms.
- **New press (`mask != last_mask`)**:
  - If the previously held key (`held_key`) was not consumed (`!sm.is_held_key_consumed()`), `sm.on_key_release(held_key)` is called.
  - It resets `press_start_time`, `last_repeat_time` and `last_user_activity`.
  - If `sm.is_held_key_consumed()` is active (e.g. after holding `Escape` in `RunnerScreen` or holding `Enter` for 500 ms in `HardwareScreen`), it waits for all buttons to be released before accepting new presses.
  - If the screen is sleeping (`is_sleeping`), the first press only wakes it and the key action is not performed (preventing an accidental selection in the dark).
  - **Suppressing the click sound while a program runs**: the click sound (`ev3::Sound::play_tone(1100, 25, -1, false)` — a 1100 Hz tone for 25 ms, called directly from the loop) plays only when `sm.config().click == true` **and at the same time** `!prog_active`, where `prog_active = (scr_now && scr_now->is_running_program()) || sm.is_lcd_suspended()`. A running user program is therefore not disturbed by menu clicks.
- **Holding a key (`mask == last_mask && held_key != Key::None`)**:
  - `hold_ms` is computed and `sm.on_key_hold(held_key, hold_ms)` is called.
  - **Repeat suppression for `Enter` and `Escape`**: auto-repeat (`INITIAL_REPEAT_DELAY = 400 ms`, `REPEAT_INTERVAL = 80 ms`) starts **exclusively** for the directional keys (`Up`, `Down`, `Left`, `Right`). `Enter` and `Escape` never repeat automatically as navigation taps.
- **All keys released (`mask == 0`)**:
  - Calls `sm.on_key_release(held_key)`, resets the state, calls `sm.clear_held_key_consumed()` and, for an open choice modal, clears the `set_choice_modal_ignore_first_enter(false)` flag.

#### Redraw timing and power management
- A periodic tick runs every `80 ms` (if the active screen returns `needs_periodic_redraw() == true`) or `200 ms`.
- **LCD sleep (`sleep`)**: after `30 s`, `1 min` or `5 min` of inactivity (and if `!sm.is_lcd_suspended()`), the display is cleared (`ev3::Display::update()` with an empty picture). Even during sleep `sm.tick()` is called, so that e.g. `RunnerScreen` keeps draining the child's output pipe.
- **Auto poweroff (`auto_off`)**: after `15 min`, `30 min` or `1 hr` of inactivity it triggers `poweroff`, but it never runs while a program is active (`prog_running` keeps resetting the idle timer), while the LCD is suspended, or while a computer is connected (`sm.is_connected()`).
- **Protecting `/dev/fb0` from being overwritten**: right before drawing, the loop checks `!sm.is_lcd_suspended()` again and lets the running program's `on_tick()` run; after the program has drawn, it updates the framebuffer hash.
- **Heartbeat for the PID 1 watchdog**: every second the loop writes an incrementing counter to `/var/run/menu_heartbeat`. With `WATCHDOG=1` in `EV3BOOT.INI`, PID 1 checks it (see [chapter 03](./03-init-services-and-memory.md)).

---

## 2. `Canvas` (`include/Canvas.hpp`, `src/Canvas.cpp`)

`Canvas` represents a 1-bit software framebuffer in memory:
- Dimensions: `LCD_WIDTH = 178`, `LCD_HEIGHT = 128`, `LCD_STRIDE = 24` bytes per row (a 32-bit-aligned 1-bit row), total size `LCD_BUFFER_SIZE = 3072` bytes (`alignas(8) std::array<uint8_t, 3072>`).
- **Inversion**: `set_inverted(bool)` and `invert()` toggle the display (XOR `0xFF` over the whole buffer).
- **Graphics primitives**: `px()`, `rect()`, `stroke_rect()`, `round_rect()`, `fill_round_rect()`. Bulk operations over rectangles use the `for_each_rect_byte()` template, which writes whole bytes using `std::memset` and edge bits using precomputed masks.
- **5×7 font and Unicode**: `FONT5X7_ASCII` (characters 32–126) is transposed into row bitmasks at `constexpr` compile time. Selected UTF-8 characters are supported as well (`°`, `·`, `²`, `—`, `…`, `‹`, `›`, `▶`, `✓`). When `max_w` is exceeded, `text()` draws an ellipsis (`…`) at the end.
- **Icons (`icon7`)**: a set of 23 built-in 7×7 px icons (`wifi`, `bt`, `usb`, `lock`, `folder`, `file`, `exec`, `chip`, `proc`, `gear`, `power`, `reboot`, `close`, `shift`, `sound`, `info`, `link`, `batt`, `edit`, `screen`, `disk`, `scan`, `led`).

---

## 3. `ScreenManager` (`include/ScreenManager.hpp`, `src/ScreenManager.cpp`)

The `ScreenManager` singleton manages the screen stack (`std::vector<std::unique_ptr<Screen>> stack_`), the `MenuConfig` configuration, the top status bar and modal dialogs.

### 3.1 Top status bar (`y = 0..10`)
It is refreshed every `1 s` in `refresh_status_bar()`:
- **Left — IP address**: network status is sent by the `ev3netd` service via `NetMonitor` (its own thread, the menu never waits for the network).
- **Right — status icons and battery** (if no toast is active):
  - **Wi-Fi (`wifi`)**: shown when the brick is connected.
  - **Bluetooth (`bt`)**: shown when Bluetooth is on or connected.
  - **USB (`usb`)**: shown when the brick is communicating with a computer.
  - **Battery**: reads `ev3::Battery::voltage_mv()` and `percentage()`, draws an 11×7 px battery symbol with proportional fill and a text in `%` or `V` (according to `config_.batt_unit`).
- **Toast notification (`toast(msg, duration_ms = 1800)`)**: temporarily replaces the right part of the status bar with a rounded inverted label. A message longer than 28 characters is shown as a `message()` window instead.

### 3.2 Modal dialogs
All modals use the common opaque frame `Canvas::frame()` (clears the background and draws outer and inner `round_rect` with a 2 px gap):
1. **Confirm dialog (`open_confirm`)**: size `146 × 62` px, query text and `Yes` / `No` buttons (`Left`/`Right` toggle, default `No`).
2. **Power modal (`open_power_modal`)**: size `122 × 66` px, opened by pressing `Escape` on `HomeScreen`. It offers 3 items: `Power Off` (`poweroff &`), `Reboot` (`reboot &`), `Cancel` (default selection `sel = 2`).
3. **Choice modal (`open_choice_modal`)**: universal choice list for `ItemKind::Choice` items or choosing a sensor mode:
   - Width `122` px, height up to `114` px (`row_h = 18` px, max. 5 visible items without scrolling).
   - It shows the `exec` icon at the currently selected value.
   - If there are more items than `max_vis`, it draws **top and bottom scroll arrows** (in the middle of the frame, 4 px high triangles) and a **dotted scrollbar** on the right (a `px` every 2 px + a rounded thumb).
   - The `choice_ignore_first_enter_` flag prevents an accidental immediate confirmation of the choice when the modal was opened by a long `Enter` hold.

---

## 4. `ListScreen` (`include/ListScreen.hpp`, `src/ListScreen.cpp`)

The base class for all list screens (`HomeScreen`, `FileBrowserScreen`, `HardwareScreen`, `NetworkScreen`, `SettingsScreen`, etc.):
- It draws a header with a `<` indicator and a separator line at `y = 23` (if `!is_home_`).
- Rows are `row_h = 14` px high (`vis_rows = 7` for submenus, `8` for home).
- It supports all `ItemKind` item types (`MenuItem.hpp`):
  - `Nav` — navigation to a submenu (`>` on the right).
  - `Action` — runs the lambda action when `Enter` is pressed.
  - `Toggle` — an `ON`/`OFF` switch drawn as a rounded slider (`16 × 9` px).
  - `Choice` — a rounded label with the current value on the right; `Left`/`Right` cycles the options, `Enter` opens the `Choice modal`.
  - `Slider` — a graphical progress indicator (`24 × 5` px) and a numeric value with a unit; `Left`/`Right` change the value by `step`.
  - `Info` — read-only.
- When the list overflows, it draws an up/down arrow at `x = 174` and a dotted scrollbar.

---

## 5. Overview of screens (`include/screens/`, `src/screens/`)

### 5.1 `HomeScreen`, `ProgramsScreen`, `ProcessesScreen`, `ProcessDetailScreen` (`HomeScreen.hpp/cpp`)
- **`HomeScreen`**: the main menu with the centred title `"Main Menu"` and 6 items (`Programs`, `File Browser`, `Port View`, `Network`, `Processes`, `Settings`). Pressing `Escape` opens the Power modal.
- **`ProgramsScreen`**: scans `/home/root/bricked/programs` and `/home/root` and lists executable files (`.jar`, `.sh`, `.py`, or files with the `exec` bit). It also offers a `Samples` entry (from `/home/root/bricked/samples`, if it exists) and browsing of subdirectories. Launching opens `RunnerScreen`.
- **`ProcessesScreen` & `ProcessDetailScreen`**: reads `/proc` (state, `utime + stime` to compute CPU %, `statm` for RSS memory, `Uid` via `getpwuid`). In the process detail it can send `SIGTERM` or (after confirmation) `SIGKILL`.

### 5.2 `FileBrowserScreen` (`FileBrowserScreen.hpp/cpp`)
- Default root `/home/root` (`default_root()`, or `/` if `/home/root` does not exist), sorts folders before files, hides items beginning with `.` and shows formatted sizes (`B`, `K`, `M`).
- Executable files (`.jar`, `.sh`, `.py` or with the `exec` permission) are marked with the `exec` icon.
- **File context menu**: pressing `Enter` on a file opens its own modal window (`126` px wide, max. 5 visible items with scroll arrows and a dotted scrollbar) with the actions:
  - `Run` (only for executable files → `RunnerScreen`)
  - `Play` (only for `.wav` and `.rsf` files)
  - `View` (`ViewerScreen`); for a folder the menu offers `Open`
  - `Copy` / `Cut (Move)` — saves the source into the static clipboard `clipboard_`; in the target folder the actions `Paste: <file>` / `Move: <file>` and `Cancel paste` then appear at the top. Copying/moving and deletion run in the background in a thread (`std::thread`) and pass the state through `SharedState` + `on_tick()`. When copying into the same folder it automatically generates the name `<stem>_copy<ext>`. When a file of the same name already exists at the destination, it asks whether to replace it. A folder cannot be pasted into itself.
  - `Delete` — asks for confirmation via `open_confirm()` and deletes the file (or a folder with all its contents) in the background.
- The `Right` key opens the context menu of the selected item, including folders; `..` navigates to the parent directory.

### 5.3 `HardwareScreen` — Port View (`HardwareScreen.hpp/cpp`)
- It shows 4 output ports (`A`–`D`, `ev3::Motor` objects) with the current tachometer angle (`°`) and 4 input ports (`S1`–`S4`, `ev3::Sensor` objects) with the detected type, mode and value.
- **Re-probe & refresh**: ports are re-detected every `1200 ms`, values are refreshed every `200 ms`.
- **Smooth motor jog**: holding `Left` or `Right` on the selected motor calls `run_direct(-35)` / `run_direct(35)`. If no repeat arrives within `250 ms` or the user releases the key (`on_key_release`), the motor stops (`Stop::Brake`). `Enter` on a motor resets the tachometer (`reset_position(0)`).
- **500 ms `Enter` hold on a sensor → Mode Modal**:
  - A short tap of `Enter` on the gyroscope starts calibration in the background (`GYRO-RATE` → `150 ms` → `GYRO-ANG`).
  - Holding `Enter` for `>= 500 ms` (`on_key_hold`) consumes the held key (`consume_held_key()`), reads the sensor's supported modes (`modes()`, filtering out the calibration modes `*CAL*`), converts them to friendly names (`friendly_mode_name`) and opens the `Choice modal` with `set_choice_modal_ignore_first_enter(true)`.

### 5.4 `RunnerScreen` (`RunnerScreen.hpp/cpp`)
- It starts the selected program in a new process (`fork()` + `setpgid(0, 0)`). `stdout` and `stderr` are redirected to a pseudo-terminal from `launch::terminal()`; the menu reads its master side through the non-blocking descriptor `pipe_fd_`. Before start it switches the governor to `performance`; when the program ends it returns the governor to the menu setting.
- **Choosing how to start by extension** (`launch::command()`):
  - `.py` → `python3 -u <path>`, or `micropython <path>` when the first line `#!` names it
  - `.sh` → `sh <path>`
  - `.jar` → `$BRICKED_HOME/bin/jrun -jar <path>` (default `/home/root/bricked`)
  - others → direct `execvp`
- **The `"Starting..."` popup and handing over `/dev/fb0` via an FNV-1a hash**:
  - While the program starts — for at least `450 ms`, and for a silent program until `ProgramWatch::is_loaded()` considers it loaded, at most 20 s — it draws the animated 8-point spinner `"Starting..."`.
  - `watch_display()` watches the child from the outside. `ProgramWatch::has_display()` checks `/proc/<pid>/maps` and `/proc/<pid>/fd` for `/dev/fb0`; when the program opens or maps it, the menu suspends the LCD at once and waits up to 700 ms for the contents of `/dev/fb0` to change. If it does not change, the program only opened the display and the menu takes it back. A changed picture is recognised by comparing the FNV-1a hash (`ScreenManager::read_fb0_hash()`) with `last_fb_hash()`; the menu then keeps `is_graphics_ = true` and `ScreenManager::set_lcd_suspended(true)`.
- **Stopping by holding `Back`**: a progress bar appears at the bottom edge. After `1000 ms` the program receives `SIGINT`; after `3000 ms` the menu ends it (`SIGTERM`, then `SIGKILL` after 300 ms) and returns with the message `Program stopped`.
- **Safety cleanup (`cleanup_hardware()`)**: when the process ends (and in the destructor) it also ends the processes that the program left running in the background, stops the sound, returns the motors to the default state (`Motor::reset()`), sets the LED according to the menu settings and goes through `/sys/class/lego-port/*`: every input port (`:in`) left in a mode other than `auto` (e.g. `ev3-analog`, `nxt-i2c`, `raw`) is switched back to `auto`.

### 5.5 `SettingsScreen` (`SettingsScreen.hpp/cpp`) & `NetworkScreen` (`NetworkScreen.hpp/cpp`)
- **`SettingsScreen`**: `Sleep After`, `Invert Colors`, submenus `Audio & LED` (`AudioLedScreen` — volume, key clicks, LED colour/trigger, test beep), `Power & CPU` (`PowerCpuScreen` — battery voltage/current, temperature, CPU frequency, choosing the `scaling_governor`, `Auto Poweroff`), `Storage` (`StorageScreen` — SD card size, root, RAM, `/tmp`, `sync`, cleaning rotated logs in `/var/log`), `System Info` (`SystemInfoScreen` — kernel, memory, load, uptime, gateway, DNS, `KernelModulesScreen`, `dmesg` via `klogctl` in `ViewerScreen`, saving the `EV3REPORT.TXT` report to the card) and `Reset Defaults`.
- **`NetworkScreen`**: Wi-Fi, Bluetooth, USB, remote access (SSH), IP address, brick name and interfaces. All via the `ev3netd` service, see [chapter 04](./04-network-bluetooth-and-usb.md). A pairing request appears above the current screen (unless a program is running or another dialog is open) and the preselected answer is `Yes`. Wi-Fi and Bluetooth scan by themselves in the background; an icon at the top right indicates this. When the list changes, the selection stays on the same item.
- **Messages**: the screen title never changes. Short messages are in the status bar (`toast`), longer ones and all errors in a window with an `OK` button (`message`). Running work is shown by a window with three squares (`show_activity`); `Back` hides it and the work continues. A background search does not report errors.

### 5.6 `ViewerScreen` (`ViewerScreen.hpp/cpp`)
- A text file and log viewer (an `RO` label at the top right) with line numbers in the left column (`kGutterX = 19`), up to 500 loaded lines, tabs replaced by two spaces, a vertical scrollbar and horizontal scrolling (`Left`/`Right` by 4 characters). The bottom bar shows `L<line>/<total>`, the horizontal offset `+<col>c` and the file size.

### 5.7 `EditorScreen` (`EditorScreen.hpp/cpp`)
- A dual editor for entering text strings and IPv4 addresses:
  - **Text mode (`Mode::Text`)**: a virtual QWERTY keyboard with 3 layouts (`Lower`, `Upper`, `Symbols`), 5 key rows (`SH`, `SYM`/`ABC`, `SPACE`, `DEL`, `OK`) and support for password masking (`*`).
  - **IP mode (`Mode::Ip`)**: 12 individually editable digits in 4 octets, with the first digit of an octet limited to `0..2` and the octet clamped to `0..255`.
