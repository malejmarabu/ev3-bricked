# 04 — Síť: USB, Wi-Fi a Bluetooth

Celou síť řídí jedna služba, `ev3netd` (`system/ev3netd/`). Menu, příkaz `ev3net` i programy jí jen posílají požadavky. Nikdo jiný síť nenastavuje, takže se nastavení nemohou navzájem přepisovat.

```
  ev3menu   ev3net   C++ / Python / Java
      └────────┼────────────┘
               ▼  /run/ev3/net.sock
            ev3netd ──► wpa_supplicant   Wi-Fi
               │ ├────► bluetoothd       Bluetooth (přes D-Bus)
               │ ├────► configfs         USB
               │ ├────► udhcpc, udhcpd   adresy
               │ └────► dropbear         SSH a SFTP
               └──────► ev3.local        mDNS
```

Službu spouští `/etc/init.d/S30network.bg`. Po pádu ji spustí znovu a chyby píše do `/run/ev3/netd.log`. Nastavení je v `/etc/ev3net.conf`.

---

## 1. Jak se připojit

### 1.1 Z počítače ke kostce

| Spojení | Co udělat | Adresa kostky |
| :--- | :--- | :--- |
| **USB kabel** | Připojit kabel. Na počítači se nic nenastavuje. | `ev3.local` nebo `10.0.1.1` |
| **Bluetooth** | Spárovat kostku a připojit se k její síti (ve Windows „Připojit pomocí → Přístupový bod“). | `ev3.local` nebo `10.0.1.1` |
| **Wi-Fi** | V menu `Network > Wi-Fi` vybrat síť. | `ev3.local` nebo adresa v horním řádku displeje |

Potom:

```sh
ssh root@ev3.local
sftp root@ev3.local
```

SSH se zapne až po nastavení hesla: v menu `Network > Remote Access > Set password`, nebo jako `DEV_PASSWORD` v `EV3BOOT.INI` na kartě. Kostka bez hesla nikoho nepustí dovnitř.

### 1.2 Z kostky k počítači

| Spojení | Co udělat |
| :--- | :--- |
| **Internet přes USB** | Na počítači zapnout sdílení internetu pro síť kostky. Kostka to pozná a vezme si adresu od počítače. |
| **Síť přes Bluetooth** | V menu vybrat počítač nebo telefon a zvolit `Join its network`. |
| **Sériový port přes Bluetooth** | V menu `Open serial port`. Programy pak používají soubor `/run/ev3/serial`. |

---

## 2. USB

| Režim | Pro koho |
| :--- | :--- |
| `auto` (výchozí) | Začne s NCM. Když ho počítač do 20 sekund nezačne používat, přepne na RNDIS a zapamatuje si, co fungovalo. |
| `ncm` | Windows 11, Linux, macOS |
| `rndis` | starší Windows; ostatní systémy použijí ECM ve druhé konfiguraci |
| `serial` | konzole bez sítě (port COM) |
| `off` | vypnuto |

Když počítač kostku vidí, ale spojení nedokončí v žádném režimu, menu ukáže `No answer`. Chyba je pak na počítači. Po novém připojení kabelu to kostka zkusí znovu od začátku. Ve Windows pomůže restart: ovladač se nenainstaluje, dokud neběží „Služba instalace sítě“.

Řadič USB v kostce odpojení kabelu nehlásí, jen „uspáno“, stejně jako u spícího počítače. `ev3netd` proto po 3 sekundách ukáže `No cable` a další probuzení bere jako nové připojení.

Každá kostka má vlastní sériové číslo (adresu Bluetooth z paměti EEPROM), podle kterého ji počítač pozná.

Konzole v režimu `serial` je bez hesla. Kdo drží kabel, může stejně vyndat kartu.

USB kabel a příchozí Bluetooth sítě jsou spojené do mostu `br0`. Když má počítač vlastní DHCP server (sdílí internet), kostka si od něj vezme adresu. Jinak má kostka `10.0.1.1` a počítači adresu přidělí sama. Nepošle mu bránu ani DNS, takže počítač dál používá svůj internet.

Když počítač začne internet sdílet až později, kostka to pozná do půl minuty. Po každém přerušení kabelu si adresu ověří znovu.

Linux na počítači občas přehlédne zprávu, že je kostka připojená, a síť pak mlčí (chyba v ovladači `usbnet`). Když od počítače do 6 sekund nic nepřijde, `ev3netd` se ohlásí znovu, nejvýš dvakrát.

---

## 3. Wi-Fi

Potřebuje USB adaptér v bočním portu kostky. Firmware podporovaných čipů (Realtek, Ralink/MediaTek, Atheros) instaluje `scripts/install_network.sh`.

- Uložené sítě jsou ve `wpa_supplicant.conf` a kostka se k nim připojuje sama.
- Nová síť se uloží, až když se k ní jednou podaří připojit. Špatné heslo tak po sobě nic nenechá.
- Adresa je z DHCP, nebo pevná (`Network > IP Address`).

---

## 4. Bluetooth

Používá BlueZ 5.79 a D-Bus 1.14.10, které překládá `scripts/build_bt_minimal.sh`. Čip TI na desce obsluhuje jádro a nahraje do něj firmware z `/lib/firmware/ti-connectivity/`.

- **Párování**: na obou stranách se ukáže stejný kód a na kostce se potvrdí v okně přes celé menu. Na potvrzení je 30 sekund. Stará zařízení, která chtějí PIN, dostanou `1234`.
- **Jméno**: mění se v `Network > Bluetooth > Name`. Položka `Network > Name` změní zároveň i síťové jméno (`<jméno>.local`).
- **Hledání**: obrazovka `Bluetooth` hledá zařízení sama, krátce a s přestávkami. Během hledání totiž kostka špatně slyší počítač, který se k ní chce připojit. Jakmile se někdo připojí, hledání skončí.
- **Párování z Windows hned selže** („Zkuste svoje zařízení připojit znova“) a v `ev3net bt trace` není žádné spojení: chyba je ve Windows, ke kostce se požadavek nedostal. V Prohlížeči událostí je zdroj `DeviceAssociationService`, číslo 3508. Pomáhá restart počítače.
- **Párování nejde**: v počítači odebrat starý záznam kostky (zůstane po novém nahrání karty) a spárovat ji znovu.
- **Síť (PAN)**: kostka je přístupový bod, umí se ale i připojit k cizí síti.
- **Programy**: spárovaný počítač se připojí přímo ke službě `ev3link` (RFCOMM, kanál 22) a síť k tomu nepotřebuje. Používá to příkaz `ev3`, VS Code a IntelliJ IDEA, viz [kapitola 11](./11-pocitac-a-ide.md).
- **Sériový port (SPP)**: v obou směrech, vždy jako `/run/ev3/serial`. Dá se otevřít jako běžný soubor.

---

## 5. Příkaz `ev3net`

```sh
ev3net                              # stav všeho
ev3net help                         # seznam příkazů
ev3net wifi scan
ev3net wifi connect "Moje síť" heslo
ev3net bt pair AA:BB:CC:DD:EE:FF
ev3net bt connect AA:BB:CC:DD:EE:FF serial
ev3net usb mode rndis
ev3net host name robot              # pak robot.local
```

Když se příkaz nepovede, vypíše důvod a vrátí 1. Když služba neběží, vrátí 2.

---

## 6. Z programu

Třídy `Network`, `Wifi`, `Bluetooth`, `Usb` a `Connection` jsou stejné v C++, Pythonu i Javě. Celý seznam je v [kapitole 06](./06-programovani.md#2-společné-api).

```python
from ev3core import *

Wifi.connect("Moje síť", "heslo")
print(Network.address(), Bluetooth.name())
```

### 6.1 Zprávy mezi kostkami a počítačem

Jedna strana čeká (`accept`), druhá se připojí (`connect`). Potom si obě posílají texty. Je jedno, jestli vede spojení přes Wi-Fi, USB nebo Bluetooth síť.

```python
other = Network.accept()               # první kostka, nebo program na počítači
print(other.receive())
other.send("mám to")
```

```python
other = Network.connect("ev3.local")   # druhá kostka
other.send("ahoj")
print(other.receive(1000))             # None, když do sekundy nic nepřijde
```

- Jedna zpráva je jeden řádek textu v UTF-8, nejvýš 16 000 bajtů. Na počítači proto stačí obyčejný TCP soket, třeba `ncat ev3.local 5000`.
- Výchozí port je 5000.
- Když druhá strana skončí, `receive()` ohlásí chybu. Zprávy odeslané předtím ještě doručí. Vypnutou kostku pozná asi do 25 sekund.
- Spojení není šifrované, hodí se jen do vlastní sítě.

Bez sítě funguje totéž přes sériový port Bluetooth:

```python
Bluetooth.connect("AA:BB:CC:DD:EE:FF", "serial")
other = Bluetooth.open_serial()
other.send("ahoj")
```

Hotová ukázka je `messages` ve složce `Samples`, v Javě `Messages`.

---

## 7. Když něco nefunguje

V menu `Settings > System Info > Save report to SD card` (nebo příkaz `ev3net report`) uloží na kartu soubor `EV3REPORT.TXT`. Karta se dá přečíst v počítači a soubor obsahuje stav sítě, záznam služby `ev3netd` a zprávy jádra. Hesla v něm nejsou, jména sítí a zařízení ano. Ukládání trvá několik sekund. Kartu vyndej, až když menu ohlásí, že je hotovo, a kostku předtím vypni.

Pro Bluetooth je v souboru i posledních 300 příkazů a událostí čipu (`ev3net bt trace`). Je z nich vidět, proč spojení nebo párování skončilo, například `pairing ended: 05` je špatné ověření. Párovací klíče se neukládají. Důvody slovy jsou v záznamu služby: `bluetooth: connection closed: …`.

---

## 8. Testy

`system/ev3netd/test/run-qemu.sh` spouští službu v QEMU proti simulovanému počítači, přístupovému bodu a druhé kostce:

| Test | Co ověřuje |
| :--- | :--- |
| `usb` | režimy, přepnutí NCM/RNDIS, počítač, který neodpovídá, odpojený a znovu připojený kabel, adresy, sdílení internetu, konzole, SSH, `ev3.local`, `ev3net report` |
| `wifi` | hledání, špatné heslo, chybějící síť, připojení, otevřená síť, pevná adresa, zapomenutí |
| `bt` | párování potvrzené tlačítky v menu, síť a sériový port v obou směrech, záznam čipu bez klíčů. Smí běžet jen jednou najednou. |
| `menu` | síťové obrazovky menu |
| `sound` | tóny a soubory WAV/RSF |

Simulace nenahradí skutečný Bluetooth čip, USB řadič, Wi-Fi adaptéry ani Windows. To je potřeba vyzkoušet na kostce.
