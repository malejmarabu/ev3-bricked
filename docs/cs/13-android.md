# 13 — Aplikace pro Android

Z telefonu uděláš ovladač, jaký zrovna potřebuješ. Aplikace umí i spouštět a psát programy a ukazuje displej, motory a senzory kostky.

![Řízení vozítka](../../tools/android/images/drive.png)

## 1. Instalace

Potřebuješ Android 8 nebo novější a na kostce systém se službou, která umí řízení. Starší kartu nejdřív aktualizuj (kapitola 11, část 8).

Zkopíruj `ev3-bricked-<verze>.apk` do telefonu a otevři ho. Telefon se jednou zeptá, jestli smí instalovat aplikace z tohoto zdroje. Z počítače to jde i přes `adb install`.

## 2. Připojení

Klepni vpravo nahoře na **Připojit**.

- **Bluetooth**: na kostce zapni v nastavení Bluetooth viditelnost, v telefonu dej **Hledat** a párování potvrď na obou stranách. Příště stačí vybrat jméno.
- **Wi-Fi**: kostka i telefon musí být ve stejné síti a telefon s ní musel být jednou spojený přes Bluetooth. Tehdy dostane klíč, bez kterého kostka po Wi-Fi nikoho nepustí.

Poslední kostka se připojí sama. Když spojení vypadne, aplikace ho zkouší obnovit.

## 3. Vozítko

**Nové vozítko** se zeptá, jak zatáčí, a ovládání připraví:

| Typ | Motory |
| :--- | :--- |
| Jako tank | zatáčí rozdílnou rychlostí levé a pravé strany |
| Jako auto | jedny motory pohánějí, jiný natáčí kola |
| Něco jiného | nejezdí, třeba jeřáb |

Každý ze čtyř motorů má svoji roli. Pohánět můžou i dva na jedné straně. Zbylé jsou **pomocné**, třeba na rameno nebo výtah, a ovládají se dvěma tlačítky, táhlem na rychlost nebo táhlem na úhel.

Řídit se dá joystickem, dvěma páčkami, táhly, volantem nebo nakláněním telefonu. Zvlášť pro jízdu a zvlášť pro pomocné motory nastavíš **nejvyšší rychlost, zrychlení a zpomalení**. Nakonec vybereš, které senzory má plocha ukazovat.

### Úpravy

Tužka na obrazovce řízení zapne úpravy. Prvek přesuneš tažením a za roh změníš jeho velikost.

- **Přidat**: joystick, šipky, naklánění, táhlo, volant, tlačítko, hodnota nebo displej kostky.
- **Prvek**: popisek, barva, mrtvá zóna, jemnost kolem středu, tlačítko gamepadu. Tlačítko navíc může spustit program, zahrát tón nebo zvuk, otočit motor o úhel, rozsvítit světlo, poslat text programu nebo příkaz systému.
- **Motory**: který prvek motorem točí, jak silně a jakým směrem. Jeden motor může mít prvků víc, sečtou se. Tak funguje i zatáčení u dvou motorů.

Motor se točí jedním ze tří způsobů:

| Způsob | Na co |
| :--- | :--- |
| Výkon | jízda, nejrychlejší reakce |
| Rychlost | ramena a výtahy, drží rychlost i do kopce |
| Úhel | zatáčení, natočí se a drží. **Najít střed** otočí kola do obou krajů a nastaví prostředek |

Každý motor má i tady vlastní nejvyšší rychlost, zrychlení a zpomalení. Zrychlení je čas z nuly na plnou rychlost, zpomalení cesta zpátky. Když změníš směr, motor nejdřív zpomalí na nulu a pak se rozjede. U úhlu se nastavuje jen rychlost.

Motor s táhlem na úhel se po připojení nepohne, dokud se táhla nedotkneš. **STOP** zastaví všechno hned, bez ohledu na zpomalení.

Vozítko jde duplikovat, sdílet a uložit do souboru.

### Gamepad

Připoj ho k telefonu a u prvku vyber, která páčka nebo tlačítko ho ovládá.

## 4. Odezva

Číslo nahoře je čas od odeslání povelu po jeho potvrzení kostkou. Když kostka mlčí, roste.

- Telefon posílá vždycky celý stav motorů a čeká na potvrzení nejvýš dvou zpráv. Staré povely se proto nehromadí.
- Kostka použije jen nejnovější zprávu a během řízení má služba přednost před ostatními.
- Když půl vteřiny nic nepřijde, **motory se zastaví**. Zastaví se i při odchodu z aplikace.

Pomalejší odezvu způsobí hlavně vzdálenost, zarušená Wi-Fi a displej kostky na ploše. Přes Bluetooth ho v takovém případě odeber.

Program a řízení se o motory běžně nedělí: když program běží, řízení počká. V nastavení vozítka jde povolit **Řídit i při běhu programu**, program pak má používat jiné motory.

## 5. Kostka, programy a další

- **Kostka**: živý displej, tlačítka (jdou i podržet), motory a senzory s grafem. Každou část jde skrýt.
- **Programy**: soubory na kostce, spuštění s výstupem, text pro program, nahrávání a stahování. Editor umí barvy pro Python.
- **Další**: terminál, obrázek displeje, zprávy systému, přejmenování, restart a vypnutí.

Program čte text z telefonu jako běžný vstup:

```python
import sys
from ev3core import *

for line in sys.stdin:
    if line.strip() == "chytni":
        Motor(Port.A).run_angle(90)
```

## 6. Co aplikace neumí

Ladění, překlad Javy a C++, aktualizaci systému a instalaci Javy. Na to je počítač (kapitola 11). Hotový `.jar` nebo přeložený program ale spustí.

## 7. Sestavení

Potřebuješ JDK 21 a [Android SDK](https://developer.android.com/studio) v `~/android-sdk` nebo v `ANDROID_HOME` (`platforms;android-37.2`, `build-tools;36.0.0`).

```bash
make android               # output/tools/ev3-bricked-<verze>.apk
scripts/test_android.sh    # testy proti opravdové službě ev3link s napodobenými motory
scripts/test_android.sh serve   # jen napodobená kostka, z emulátoru je na 10.0.2.2:26018
```

Zdrojový kód je v `tools/android`: `link` je spojení, `drive` výpočet motorů a odesílání, `ui` obrazovky. Zprávy popisuje `system/ev3link/README.md`.
