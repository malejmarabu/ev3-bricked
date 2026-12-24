# EV3 Bricked OS

Write a program for your robot, press F5 and it runs on the brick. For **Python, Java and C++**, over a **USB cable, Wi-Fi or Bluetooth**.

![The brick in VS Code: display, buttons, motors and sensors](images/panel.png)

> The brick needs the system [Bricked OS](https://github.com/malejmarabu/ev3-bricked) on its SD card. The original firmware in the brick is not changed. The extension does not work with leJOS, ev3dev or the LEGO firmware.

## What it can do

- **Run**: one button builds, uploads and starts the program. It runs in a terminal where it can also ask questions, errors of the compiler are marked in the source. When the connection is lost, the program goes on and the terminal finds it again.
- **Data**: files that a program has written are offered for download into the folder `ev3-data`.
- **Debug**: breakpoints with conditions, steps, logpoints, exceptions. Variables can be watched and changed while the robot stands still.
- **Connect by itself**: cable first, then Wi-Fi and Bluetooth. Bluetooth needs only pairing, no network (PAN).
- **The brick on your screen**: live display, buttons that work with the mouse and the keyboard, charts of motors and sensors. The eye above the brick hides the parts that you do not need.
- **Files**: open, edit, rename and delete programs on the brick, upload them with drag and drop.
- **Care of the brick**: updates of the system without the SD card, restart, rename, SSH, battery in the status bar. More bricks can be connected at once.

## Start

1. Write [the image of Bricked OS](https://github.com/malejmarabu/ev3-bricked/releases) to an SD card and start the brick with it.
2. Connect the USB cable, or pair the brick in the Bluetooth settings of the computer.
3. Click the EV3 icon in the side bar and choose **New project**.
4. Press **F5**.

## What you need on the computer

| For | |
| :--- | :--- |
| everything | Python 3.9 or newer |
| Java | JDK 9 or newer. Java on the brick is installed with **EV3: Install Java on the brick** |
| C++ | `g++-arm-linux-gnueabi`, in Windows inside WSL. For debugging also `gdb-multiarch` |

Works in Windows and Linux. In macOS only over the cable and Wi-Fi. MicroPython programs can be started, not debugged.

## Settings

| Setting | |
| :--- | :--- |
| `ev3.python` | Python on this computer, when it is not found automatically |
| `ev3.saveBeforeRun` | save all files before the start |
| `ev3.console` | programs run in a `terminal` or in the `debugConsole` |
| `ev3.data` | download files that a program has written: `ask`, `always` or `never` |
| `ev3.updates` | another project on GitHub with updates of the system |

With `"stopMotors": true` in `launch.json` the motors stop when the program stops at a breakpoint.

## Privacy

The extension sends no data about you. It connects only to your brick, and to GitHub to look for a new version of the system.

---

Free software, license GPL-3.0. The Java API is based on [leJOS EV3](https://lejos.sourceforge.io).
LEGO, MINDSTORMS and EV3 are trademarks of the LEGO Group, which does not sponsor, authorize or endorse this project.
