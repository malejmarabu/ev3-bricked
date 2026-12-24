# 04 — Network: USB, Wi-Fi and Bluetooth

The whole network is controlled by a single service, `ev3netd` (`system/ev3netd/`). The menu, the `ev3net` command and programs only send it requests. Nothing else configures the network, so the settings cannot overwrite one another.

```
  ev3menu   ev3net   C++ / Python / Java
      └────────┼────────────┘
               ▼  /run/ev3/net.sock
            ev3netd ──► wpa_supplicant   Wi-Fi
               │ ├────► bluetoothd       Bluetooth (via D-Bus)
               │ ├────► configfs         USB
               │ ├────► udhcpc, udhcpd   addresses
               │ └────► dropbear         SSH and SFTP
               └──────► ev3.local        mDNS
```

The service is started by `/etc/init.d/S30network.bg`. The script restarts it after a crash and writes errors to `/run/ev3/netd.log`. The settings are in `/etc/ev3net.conf`.

---

## 1. How to connect

### 1.1 From a computer to the brick

| Connection | What to do | Address of the brick |
| :--- | :--- | :--- |
| **USB cable** | Connect the cable. Nothing needs to be set up on the computer. | `ev3.local` or `10.0.1.1` |
| **Bluetooth** | Pair the brick and connect to its network (in Windows, “Connect using → Access point”). | `ev3.local` or `10.0.1.1` |
| **Wi-Fi** | In the menu, go to `Network > Wi-Fi` and choose a network. | `ev3.local` or the address on the top line of the display |

Then:

```sh
ssh root@ev3.local
sftp root@ev3.local
```

SSH is enabled only after you set a password: in the menu under `Network > Remote Access > Set password`, or as `DEV_PASSWORD` in `EV3BOOT.INI` on the card. A brick without a password lets nobody in.

### 1.2 From the brick to a computer

| Connection | What to do |
| :--- | :--- |
| **Internet over USB** | Enable internet sharing for the brick's network on the computer. The brick recognizes it and takes an address from the computer. |
| **Network over Bluetooth** | In the menu, choose the computer or phone and select `Join its network`. |
| **Serial port over Bluetooth** | In the menu, `Open serial port`. Programs then use the file `/run/ev3/serial`. |

---

## 2. USB

| Mode | Who it is for |
| :--- | :--- |
| `auto` (default) | Starts with NCM. If the computer has not started using it within 20 seconds, it switches to RNDIS and remembers what worked. |
| `ncm` | Windows 11, Linux, macOS |
| `rndis` | older Windows; other systems use ECM in the second configuration |
| `serial` | a console without networking (COM port) |
| `off` | off |

If the computer sees the brick but does not complete the connection in any mode, the menu shows `No answer`. The problem is then on the computer. After you reconnect the cable, the brick tries again from the start. On Windows, a restart helps: the driver does not install until the “Network Setup Service” is running.

The brick's USB controller does not report the cable being unplugged, only “suspended”, the same as with a sleeping computer. `ev3netd` therefore shows `No cable` after 3 seconds and treats the next wake-up as a new connection.

Every brick has its own serial number (the Bluetooth address from EEPROM), which the computer uses to recognize it.

The console in `serial` mode has no password. Anyone holding the cable can remove the card anyway.

The USB cable and incoming Bluetooth networks are bridged into `br0`. When the computer has its own DHCP server (shares its internet), the brick takes its address from it. Otherwise the brick has `10.0.1.1` and assigns an address to the computer on its own. It does not send the computer a gateway or DNS, so the computer keeps using its own internet.

If the computer only starts sharing its internet later, the brick notices within half a minute. After every cable interruption it checks the address again.

Linux on the computer sometimes misses the message that the brick is connected, and the network then stays silent (a bug in the `usbnet` driver). If nothing arrives from the computer within 6 seconds, `ev3netd` announces itself again, at most twice.

---

## 3. Wi-Fi

It needs a USB adapter in the side port of the brick. Firmware for supported chips (Realtek, Ralink/MediaTek, Atheros) is installed by `scripts/install_network.sh`.

- Saved networks are in `wpa_supplicant.conf` and the brick connects to them by itself.
- A new network is saved only once a connection to it succeeds. A wrong password therefore leaves nothing behind.
- The address comes from DHCP or is static (`Network > IP Address`).

---

## 4. Bluetooth

It uses BlueZ 5.79 and D-Bus 1.14.10, which `scripts/build_bt_minimal.sh` builds. The kernel drives the TI chip on the board and loads firmware into it from `/lib/firmware/ti-connectivity/`.

- **Pairing**: the same code appears on both sides and is confirmed on the brick in a window covering the whole menu. You have 30 seconds to confirm it. Older devices that ask for a PIN get `1234`.
- **Name**: changed under `Network > Bluetooth > Name`. The `Network > Name` item also changes the network name (`<name>.local`).
- **Searching**: the `Bluetooth` screen searches for devices on its own, briefly and with pauses. During a search the brick has trouble hearing a computer that wants to connect to it. As soon as somebody connects, the search ends.
- **Pairing from Windows fails immediately** (“Try connecting your device again”) and there is no connection in `ev3net bt trace`: the error is in Windows, the request never reached the brick. In Event Viewer the source is `DeviceAssociationService`, event ID 3508. Restarting the computer helps.
- **Pairing does not work**: remove the old record of the brick on the computer (it stays after the card is reflashed) and pair it again.
- **Network (PAN)**: the brick is an access point, but it can also connect to somebody else's network.
- **Programs**: a paired computer connects directly to the `ev3link` service (RFCOMM, channel 22) and does not need a network for that. The `ev3` command, VS Code and IntelliJ IDEA use it, see [chapter 11](./11-computer-and-ide.md).
- **Serial port (SPP)**: in both directions, always as `/run/ev3/serial`. It can be opened like an ordinary file.

---

## 5. The `ev3net` command

```sh
ev3net                              # state of everything
ev3net help                         # list of commands
ev3net wifi scan
ev3net wifi connect "My network" password
ev3net bt pair AA:BB:CC:DD:EE:FF
ev3net bt connect AA:BB:CC:DD:EE:FF serial
ev3net usb mode rndis
ev3net host name robot              # then robot.local
```

When a command fails, it prints the reason and returns 1. When the service is not running, it returns 2.

---

## 6. From a program

The `Network`, `Wifi`, `Bluetooth`, `Usb` and `Connection` classes are the same in C++, Python and Java. The full list is in [chapter 6](./06-programming.md#2-common-api).

```python
from ev3core import *

Wifi.connect("My network", "password")
print(Network.address(), Bluetooth.name())
```

### 6.1 Messages between bricks and a computer

One side waits (`accept`), the other connects (`connect`). Then both send text to each other. It does not matter whether the connection goes over Wi-Fi, USB or a Bluetooth network.

```python
other = Network.accept()               # first brick, or a program on the computer
print(other.receive())
other.send("got it")
```

```python
other = Network.connect("ev3.local")   # second brick
other.send("hello")
print(other.receive(1000))             # None if nothing arrives within a second
```

- One message is one line of UTF-8 text, at most 16,000 bytes. On a computer a plain TCP socket is therefore enough, for example `ncat ev3.local 5000`.
- The default port is 5000.
- When the other side ends, `receive()` reports an error. Messages sent before that are still delivered. A switched-off brick is detected in about 25 seconds.
- The connection is not encrypted, so it is only suitable for your own network.

The same works without a network over the Bluetooth serial port:

```python
Bluetooth.connect("AA:BB:CC:DD:EE:FF", "serial")
other = Bluetooth.open_serial()
other.send("hello")
```

A ready-made sample is `messages` in the `Samples` folder, in Java `Messages`.

---

## 7. When something does not work

The menu item `Settings > System Info > Save report to SD card` (or the `ev3net report` command) saves the file `EV3REPORT.TXT` to the card. The card can be read in a computer, and the file contains the network state, the `ev3netd` service log and kernel messages. There are no passwords in it, but there are network and device names. Saving takes several seconds. Wait until the menu reports that it is done, then switch the brick off before removing the card.

For Bluetooth, the file also contains the last 300 commands and events of the chip (`ev3net bt trace`). They show why a connection or pairing ended; for example, `pairing ended: 05` means failed authentication. Pairing keys are not stored. The reasons in words are in the service log: `bluetooth: connection closed: …`.

---

## 8. Tests

`system/ev3netd/test/run-qemu.sh` runs the service in QEMU against a simulated computer, access point and second brick:

| Test | What it checks |
| :--- | :--- |
| `usb` | modes, switching between NCM and RNDIS, a computer that does not answer, an unplugged and reconnected cable, addresses, internet sharing, the console, SSH, `ev3.local`, `ev3net report` |
| `wifi` | scanning, a wrong password, a missing network, connecting, an open network, a static address, forgetting a network |
| `bt` | pairing confirmed with the buttons in the menu, the network and serial port in both directions, the chip trace without keys. It may run only once at a time. |
| `menu` | the network screens in the menu |
| `sound` | tones and WAV/RSF files |

The simulation does not replace a real Bluetooth chip, USB controller, Wi-Fi adapters or Windows. That has to be tested on the brick.
