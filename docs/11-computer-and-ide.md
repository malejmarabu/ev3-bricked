# 11 — Computer, VS Code and IntelliJ IDEA

You write the program on the computer, press one button and it runs on the brick. You see the output in the editor, you can step through the program and you can also update the brick from the computer.

| What | What it does |
| :--- | :--- |
| `ev3` | command for the terminal, does all the work |
| VS Code extension | F5, files on the brick, display, motors and sensors |
| IntelliJ IDEA plugin | green arrow, EV3 window with display and files |

## 1. Installation

On the computer you need Python 3.9 or newer. For Java you also need JDK 9 or newer. For C++ the compiler `g++-arm-linux-gnueabi`, in Windows inside WSL. For debugging C++ also `gdb-multiarch` in the same place.

```bash
make tools
```

The result is in `output/tools`. In Windows run this there:

```powershell
py install.py
```

The script installs the `ev3` command into `%USERPROFILE%\.ev3\bin`, adds it to PATH and installs the extension into VS Code. You add the plugin to IDEA via `Settings` → `Plugins` → gear → `Install Plugin from Disk` and choose `ev3-intellij.zip`. The plugin requires IDEA 2025.3 or newer.

## 2. Connecting

You set up nothing. The computer finds the brick by itself and chooses the best path:

1. **USB cable**
2. **Wi-Fi**
3. **Bluetooth**

When you unplug the cable, it switches to Wi-Fi or Bluetooth. When you plug it in, it goes back to the cable.

**Bluetooth:** pair the brick once in the Windows settings and confirm it on its display. That is all. A manual connection to the network (PAN) is not needed; the programs have their own service.

**Wi-Fi:** the computer must first connect once with the cable or over Bluetooth. The brick gives it a key during that. Without the key nobody connects over Wi-Fi.

The brick considers the cable and paired Bluetooth trustworthy: whoever has them can run programs on it.

**More bricks at once:** all of them can be connected. You choose which one to use with `ev3 use name` or in the editor with **Choose the brick**. The selected brick stays in effect until you cancel the choice (`ev3 use auto`). When it is not connected, the tool says so and never runs the program on another robot. For a single command the switch `--brick name` is enough.

## 3. The `ev3` command

```bash
ev3 status                  # connected bricks, --all also shows earlier ones
ev3 new python robot        # new project: python, micropython, java or cpp
ev3 run robot               # builds, uploads and runs, Ctrl+C stops the program
ev3 run Hello.java          # one file, also .py, .cpp, .c and .jar
ev3 run -d robot            # does not wait for the end
ev3 push robot              # uploads only
ev3 stop                    # stops the running program
```

The program runs in an interactive console: keyboard input reaches it as soon as you press Enter, Ctrl+D ends the input and the command returns the program's exit code too. Only changed files are uploaded.

| Command | What it does |
| :--- | :--- |
| `ev3 ls`, `get`, `cat`, `rm`, `mv`, `mkdir` | files, the path starts in the programs folder |
| `ev3 push file /path/on/the/brick` | uploads a file anywhere |
| `ev3 start hello.py` | runs a program that is already on the brick |
| `ev3 attach` | shows the output of the program that is running now and sends it input |
| `ev3 watch` | motors, sensors and battery live |
| `ev3 screen picture.png` | saves a picture of the display |
| `ev3 key enter` | presses a button on the brick |
| `ev3 shell`, `exec`, `logs` | terminal, one command and system logs |
| `ev3 reboot`, `off` | restarts or switches off the brick |
| `ev3 rename name` | renames the brick on the network and in Bluetooth |
| `ev3 ssh` | SSH, works over Bluetooth too. The password is set on the brick: Network → Remote Access → Set password |
| `ev3 java` | downloads Java and installs it on the brick, see chapter 9 |
| `ev3 update` | system update, see chapter 8 |
| `ev3 use name` | chooses the brick when there are more, `auto` cancels the choice |

With the `--json` switch the results are suitable for other programs.

**When the connection is interrupted,** the program keeps running. The computer looks for the brick and, once connected, shows the output that appeared meanwhile. The brick remembers the last 64 kB. Only Ctrl+C, a closed console or a button on the brick stops the program.

**Data from the program:** the tool lists the files that the program wrote into its folder when it ends. `ev3 get` downloads a file or a whole folder. The editors offer to download them into the `ev3-data` folder next to the program; that folder is not uploaded back to the brick.

## 4. Project

A folder with an `ev3.json` file is a project:

```json
{ "name": "robot", "main": "main.py" }
```

- **Python:** all files of the folder are uploaded to `programs/robot`, so modules and data work. Hidden folders, `venv`, `build` and `typings` are skipped.
- **Python without `ev3.json`:** the tool finds the modules, packages and data files that the script uses and uploads them with it to a folder named after the script. It finds only what is written directly in the program (`import motion`, `open("map.csv")`).
- **Java:** all `.java` files are compiled. The libraries from the `lib` folder and the files from `resources` are packed into one `.jar`. `main` is the main class.
- **C++:** all `.cpp` files are compiled into one program.

A new project also comes with code completion for the API in the editor.

## 5. VS Code

- **F5** or the EV3 button above the editor builds, uploads and starts the program in a terminal. Ctrl+C stops it, after it ends Enter starts it again. If you prefer the debug console, set `ev3.console`.
- The bin next to a file or folder on the brick deletes it. The icon next to a running program shows its output.
- The **Debug on EV3** button or F5 with breakpoints steps through the program, see chapter 7.
- Compiler errors are marked directly in the source code.
- The **EV3** panel on the left shows the brick with a live display and buttons, the connection and files. The buttons work with the mouse and the keyboard (arrows, Enter, Esc), and holding works on the brick too. Green ports are connected. A file on the brick can be opened, edited and saved. You can drag files from the computer onto it. The battery state is also at the bottom in the status bar. The eye icon above the brick selects what is shown: display, buttons, motors and sensors.
- Right-click on the brick in the **Connection** part: SSH, Java installation, update, rename, restart and switch off.
- The icon above the brick opens it large next to the program, with charts of motors and sensors too.

## 6. IntelliJ IDEA

- Right-click the program and choose **Run … on EV3**. In a project with `ev3.json` it is the first choice.
- The green bug steps through the program, see chapter 7.
- The **EV3** window on the right shows the brick with a live display and buttons (mouse, arrows, Enter and Esc), motors, sensors and files. The eye icon selects what is shown: display, buttons, motors and sensors, files. A hidden display is not even read from the brick. The **Brick** button has brick selection, SSH, update, rename, restart and switch off.
- Right-click on a file in the EV3 window runs it with a console, downloads or deletes it; the Delete key works too.
- New project: `File` → `EV3 Project…`

The plugin is the same for all JetBrains IDEs (version 2025.3 or newer) and does not depend on any language. IntelliJ IDEA is enough for everything:

| | Running and debugging on the brick | Code completion while typing |
| :--- | :--- | :--- |
| IntelliJ IDEA | Python, Java, C and C++ | Java, Python with the Python plugin |
| PyCharm | Python, Java, C and C++ | Python |
| CLion | Python, Java, C and C++ | C, C++ and Python |
| VS Code | Python, Java, C and C++ | according to the extension for that language |

MicroPython can be run everywhere, but not debugged.

## 7. Debugging

It works in Python, Java and C++. MicroPython cannot be debugged. But you can debug its program as Python when the first line is `#!/usr/bin/python3`.

- breakpoints, also with a condition, or logpoints that only print without stopping
- step over, into and out of, pausing a running program
- variables can be viewed and changed, expressions are evaluated directly in the program on the brick
- the program stops on an uncaught exception

The motors do not stop by themselves at a breakpoint and the robot keeps going. In VS Code you change this in `launch.json`:

```json
{ "type": "ev3", "request": "launch", "name": "EV3", "program": "${file}", "stopMotors": true, "stopOnEntry": false }
```

After continuing, the motors stay stopped until the program starts them again.

Another editor with the DAP protocol (Neovim, Emacs, Zed) uses the `ev3 dap` command. A debugger for Java only connects to the port from `ev3 run --debug 5005 Hello.java`.

## 8. System updates

The brick can be updated without taking out the card.

```bash
ev3 update bricked-1.1.0.ev3update     # from a file
ev3 update --source owner/project      # take new versions from another project
ev3 update                             # finds a new version, asks and installs it
```

Once connected to the brick, the editors themselves check whether there is a new version and ask. Without a setting, new versions are taken from the Bricked OS project. Another project is set in VS Code as `ev3.updates`, in IDEA under `Settings` → `Tools` → `EV3`.

1. Only files that differ are uploaded. An interrupted upload continues next time.
2. The brick checks the checksums and whether the new system can start at all.
3. After a restart, PID 1 swaps the files before anything else runs. A power cut does not matter; the next start continues.
4. When the new version's menu does not come up three times, the old version comes back, including the kernel.

Programs and settings that you changed stay. With the battery below 20 %, the update does not start.

The first time, you need to write the whole image to the card. An older system does not know updates. The only thing the brick does not roll back by itself is a kernel that does not start at all: then rename `uImage.old` to `uImage` on the card.

Java that the brick already has stays during an update. How to release a new version is described in [chapter 12](12-releasing.md). Updates have no signature of their own, so only set a project you trust.

## 9. Java on the brick

The GitHub release comes without Java. You install it once from the computer, on each brick separately. You need no account and no Java on the computer.

1. Switch on the brick, connect it to the computer and leave it on the charger or with a charged battery.
2. Install Java in one of these ways:
   - **Terminal:** `ev3 java`
   - **VS Code:** right-click the brick → **Install Java on the brick** → **Install**
   - **IntelliJ IDEA:** EV3 window → **Brick** → **Install Java** → **Install**
3. Wait. 115 MB is downloaded and only 19 MB is sent to the brick. The brick then prepares a class archive that makes Java start faster. It takes a few minutes, the longest over Bluetooth; do not switch the brick off meanwhile. When the brick already has Java, nothing is uploaded (`ev3 java --force` installs it again).
4. Try it, for example with a program from `ev3 new`. When Java is missing, starting the program says so.

Java on the brick stays during a system update. The computer keeps the downloaded file in `~/.ev3/java`, so another brick does not download it again.

**A computer without the internet:** download [this file](https://cdn.azul.com/zulu/bin/zulu8.98.0.201-ca-jdk8.0.514-linux_aarch32sf.tar.gz) elsewhere, copy it over and pass it unextracted:

```bash
ev3 java zulu8.98.0.201-ca-jdk8.0.514-linux_aarch32sf.tar.gz
```

**What gets installed:** OpenJDK 8 from Azul, compiled directly for the EV3 processor. It is free under the GPL-2.0 license with the Classpath exception. The tool checks the checksum and leaves out the desktop parts: windows (AWT, Swing), printing, computer sound, CORBA and web services. There is no newer Java for the EV3 processor.

Anyone who has Java SE Embedded 8 from Oracle (the SoftFP version) can keep using it. In its folder run `bin/jrecreate --profile compact2 --vm client --dest ejre`, then `ev3 java ejre`.

## 10. What happens on the brick

A program started from the computer takes over the display and buttons just like a program from the menu. Holding Back also stops it on the brick. A new program always ends the previous one. When it ends, the motors stop and the ports return to their original state.

When you close the editor, the program on the brick ends. When only the connection is interrupted, the robot keeps going.

## 11. Limitations

- Bluetooth does not work on macOS, because Python there does not support it. USB and Wi-Fi work.

## 12. When it does not work

| Problem | Solution |
| :--- | :--- |
| `no brick was found` | Check the cable or pairing. `ev3 status` shows known bricks. |
| `does not know this computer` | Connect once with the cable or over Bluetooth. |
| Bluetooth does not connect | Remove the brick in Windows and on the brick, and pair them again. |
| `is chosen but not connected` | Another brick is chosen. Use `ev3 use auto`. |
| nothing helps | `ev3 quit` ends the background process; the next command starts it again. The log is in `~/.ev3/daemon.log`, on the brick in `/run/ev3/link.log`. |

The brick can forget all computers with the `ev3link forget` command.
