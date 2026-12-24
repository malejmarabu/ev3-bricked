# 11 — Počítač, VS Code a IntelliJ IDEA

Program napíšeš na počítači, stiskneš jedno tlačítko a běží na kostce. Výpis vidíš v editoru, program můžeš krokovat a z počítače jde kostku i aktualizovat.

| Co | K čemu |
| :--- | :--- |
| `ev3` | příkaz pro terminál, dělá všechnu práci |
| rozšíření pro VS Code | F5, soubory na kostce, displej, motory a senzory |
| plugin pro IntelliJ IDEA | zelená šipka, okno EV3 s displejem a soubory |

## 1. Instalace

Na počítači potřebuješ Python 3.9 nebo novější. Pro Javu navíc JDK 9 nebo novější. Pro C++ překladač `g++-arm-linux-gnueabi`, ve Windows uvnitř WSL. Pro ladění C++ ještě `gdb-multiarch` na stejném místě.

```bash
make tools
```

Výsledek je v `output/tools`. Ve Windows tam spusť:

```powershell
py install.py
```

Skript nainstaluje příkaz `ev3` do `%USERPROFILE%\.ev3\bin`, přidá ho do PATH a nainstaluje rozšíření do VS Code. Plugin do IDEA přidáš přes `Settings` → `Plugins` → ozubené kolo → `Install Plugin from Disk` a vybereš `ev3-intellij.zip`. Plugin vyžaduje IDEA 2025.3 nebo novější.

## 2. Připojení

Nic nenastavuješ. Počítač kostku hledá sám a vybere nejlepší cestu:

1. **USB kabel**
2. **Wi-Fi**
3. **Bluetooth**

Když kabel odpojíš, přejde na Wi-Fi nebo Bluetooth. Když ho připojíš, vrátí se ke kabelu.

**Bluetooth:** kostku jednou spáruj v nastavení Windows a potvrď to na jejím displeji. Tím je hotovo. Ruční připojení k síti (PAN) není potřeba, programy mají vlastní službu.

**Wi-Fi:** počítač se nejdřív musí jednou připojit kabelem nebo přes Bluetooth. Kostka mu při tom dá klíč. Bez klíče se z Wi-Fi nikdo nepřipojí.

Kabel a spárované Bluetooth kostka považuje za důvěryhodné: kdo je má, může na ní spouštět programy.

**Víc kostek najednou:** připojené můžou být všechny. Kterou chceš použít, vybereš přes `ev3 use jmeno` nebo v editoru **Choose the brick**. Vybraná kostka platí, dokud výběr nezrušíš (`ev3 use auto`). Když není připojená, nástroj to řekne a program nikdy nespustí na jiném robotu. Pro jediný příkaz stačí přepínač `--brick jmeno`.

## 3. Příkaz ev3

```bash
ev3 status                  # připojené kostky, --all ukáže i dřívější
ev3 new python robot        # nový projekt: python, micropython, java nebo cpp
ev3 run robot               # přeloží, nahraje a spustí, Ctrl+C program zastaví
ev3 run Hello.java          # jeden soubor, také .py, .cpp, .c a .jar
ev3 run -d robot            # nečeká na konec
ev3 push robot              # jen nahraje
ev3 stop                    # zastaví běžící program
```

Program běží v interaktivní konzoli: vstup z klávesnice dostane hned po Enteru, Ctrl+D vstup ukončí a návratový kód programu vrátí i příkaz. Nahrávají se jen změněné soubory.

| Příkaz | Co udělá |
| :--- | :--- |
| `ev3 ls`, `get`, `cat`, `rm`, `mv`, `mkdir` | soubory, cesta začíná ve složce programů |
| `ev3 push soubor /cesta/na/kostce` | nahraje soubor kamkoliv |
| `ev3 start hello.py` | spustí program, který už na kostce je |
| `ev3 attach` | ukáže výstup programu, který právě běží, a pošle mu vstup |
| `ev3 watch` | motory, senzory a baterie živě |
| `ev3 screen obrazek.png` | uloží obrázek displeje |
| `ev3 key enter` | stiskne tlačítko na kostce |
| `ev3 shell`, `exec`, `logs` | terminál, jeden příkaz a systémové záznamy |
| `ev3 reboot`, `off` | restartuje nebo vypne kostku |
| `ev3 rename jmeno` | přejmenuje kostku v síti i v Bluetooth |
| `ev3 ssh` | SSH, funguje i přes Bluetooth. Heslo se nastavuje na kostce: Network → SSH |
| `ev3 java` | stáhne Javu a nainstaluje ji na kostku, viz kapitola 9 |
| `ev3 update` | aktualizace systému, viz kapitola 8 |
| `ev3 use jmeno` | vybere kostku, když je jich víc, `auto` výběr zruší |

S přepínačem `--json` jsou výsledky vhodné pro další programy.

**Když se spojení přeruší,** program běží dál. Počítač kostku hledá a po připojení ukáže výstup, který mezitím přibyl. Kostka si pamatuje posledních 64 kB. Program zastaví jen Ctrl+C, zavřená konzole nebo tlačítko na kostce.

**Data z programu:** soubory, které program zapsal do své složky, nástroj po skončení vypíše. `ev3 get` stáhne soubor i celou složku. Editory nabídnou stažení do složky `ev3-data` vedle programu, ta se na kostku zpátky nenahrává.

## 4. Projekt

Složka se souborem `ev3.json` je projekt:

```json
{ "name": "robot", "main": "main.py" }
```

- **Python:** nahrají se všechny soubory složky do `programs/robot`, takže fungují moduly i data. Skryté složky, `venv`, `build` a `typings` se vynechají.
- **Python bez `ev3.json`:** nástroj najde moduly, balíčky a datové soubory, které skript používá, a nahraje je s ním do složky pojmenované podle skriptu. Najde jen to, co je v programu napsané přímo (`import pohyb`, `open("mapa.csv")`).
- **Java:** přeloží se všechny `.java`. Knihovny ze složky `lib` a soubory z `resources` se přibalí do jednoho `.jar`. `main` je hlavní třída.
- **C++:** přeloží se všechny `.cpp` do jednoho programu.

Nový projekt má připravené i napovídání pro API v editoru.

## 5. VS Code

- **F5** nebo tlačítko EV3 nad editorem program přeloží, nahraje a spustí v terminálu. Ctrl+C ho zastaví, po skončení ho Enter spustí znovu. Kdo chce raději ladicí konzoli, nastaví `ev3.console`.
- Koš u souboru nebo složky na kostce je smaže. Ikona u běžícího programu ukáže jeho výstup.
- Tlačítko **Debug on EV3** nebo F5 s breakpointy program krokuje, viz kapitola 7.
- Chyby překladače se označí přímo ve zdrojovém kódu.
- Panel **EV3** vlevo ukazuje kostku s živým displejem a tlačítky, připojení a soubory. Tlačítka fungují myší i klávesami (šipky, Enter, Esc) a podržení platí i na kostce. Zelené porty jsou zapojené. Soubor na kostce jde otevřít, upravit a uložit. Soubory z počítače na něj můžeš přetáhnout. Stav baterie je i dole ve stavovém řádku. Ikona oka nad kostkou vybírá, co se ukazuje: displej, tlačítka, motory a senzory.
- Pravé tlačítko na kostce v části **Connection**: SSH, instalace Javy, aktualizace, přejmenování, restart a vypnutí.
- Ikona nad kostkou ji otevře ve velkém vedle programu, i s grafy motorů a senzorů.

## 6. IntelliJ IDEA

- Klikni pravým na program a zvol **Run … on EV3**. V projektu s `ev3.json` je to první volba.
- Zelený brouk program krokuje, viz kapitola 7.
- Okno **EV3** vpravo ukazuje kostku s živým displejem a tlačítky (myší, šipkami, Enter a Esc), motory, senzory a soubory. Ikona oka vybírá, co se ukazuje: displej, tlačítka, motory a senzory, soubory. Skrytý displej se z kostky ani nečte. Tlačítko **Brick** má výběr kostky, SSH, aktualizaci, přejmenování, restart a vypnutí.
- Pravé tlačítko na souboru v okně EV3 ho spustí s konzolí, stáhne nebo smaže, funguje i klávesa Delete.
- Nový projekt: `File` → `EV3 Project…`

Plugin je stejný pro všechna IDE od JetBrains (verze 2025.3 a novější), nezávisí na žádném jazyku. IntelliJ IDEA na všechno stačí:

| | Spuštění a ladění na kostce | Napovídání při psaní |
| :--- | :--- | :--- |
| IntelliJ IDEA | Python, Java, C a C++ | Java, Python s doplňkem Python |
| PyCharm | Python, Java, C a C++ | Python |
| CLion | Python, Java, C a C++ | C, C++ a Python |
| VS Code | Python, Java, C a C++ | podle rozšíření pro daný jazyk |

MicroPython jde všude spustit, ale ne ladit.

## 7. Ladění

Funguje v Pythonu, Javě a C++. MicroPython ladit nejde. Jeho program ale můžeš ladit jako Python, když je na prvním řádku `#!/usr/bin/python3`.

- breakpointy, také s podmínkou, nebo jen s výpisem bez zastavení
- krok přes, dovnitř a ven, pozastavení běžícího programu
- proměnné jde prohlížet i měnit, výrazy se počítají přímo v programu na kostce
- na nezachycené výjimce se program zastaví

Motory se na breakpointu samy nezastaví a robot jede dál. Ve VS Code to změníš v `launch.json`:

```json
{ "type": "ev3", "request": "launch", "name": "EV3", "program": "${file}", "stopMotors": true, "stopOnEntry": false }
```

Po pokračování zůstanou motory stát, dokud je program znovu nespustí.

Jiný editor s protokolem DAP (Neovim, Emacs, Zed) použije příkaz `ev3 dap`. Ladicí program jen pro Javu se připojí na port z `ev3 run --debug 5005 Hello.java`.

## 8. Aktualizace systému

Kostku jde aktualizovat bez vyndání karty.

```bash
ev3 update bricked-1.1.0.ev3update     # ze souboru
ev3 update --source vlastnik/projekt   # brát nové verze z jiného projektu
ev3 update                             # najde novou verzi, zeptá se a nainstaluje ji
```

Editory po připojení kostky samy zjistí, jestli je nová verze, a zeptají se. Bez nastavení se nové verze berou z projektu Bricked OS. Jiný projekt se nastavuje ve VS Code jako `ev3.updates`, v IDEA v `Settings` → `Tools` → `EV3`.

1. Nahrají se jen soubory, které se liší. Přerušené nahrávání příště pokračuje.
2. Kostka zkontroluje součty a jestli se nový systém vůbec dá spustit.
3. Po restartu soubory vymění PID 1 dřív, než cokoli jiného běží. Výpadek proudu nevadí, další start pokračuje.
4. Když menu nové verze třikrát nenaběhne, vrátí se stará verze i s jádrem.

Programy a nastavení, které jsi změnil, zůstanou. S baterií pod 20 % se aktualizace nespustí.

Poprvé je potřeba nahrát na kartu celý obraz. Starší systém aktualizace neumí. Jediné, co kostka sama nevrátí, je jádro, které se vůbec nespustí: na kartě pak přejmenuj `uImage.old` na `uImage`.

Java, kterou kostka už má, při aktualizaci zůstane. Jak vydat novou verzi, je v [kapitole 12](12-vydani.md). Aktualizace nemají vlastní podpis, takže nastavuj jen projekt, kterému věříš.

## 9. Java na kostce

Vydání z GitHubu je bez Javy. Nainstaluješ ji jednou z počítače, na každou kostku zvlášť. Nepotřebuješ žádný účet ani Javu na počítači.

1. Zapni kostku, připoj ji k počítači a nech ji v nabíječce nebo s nabitou baterií.
2. Nainstaluj Javu jedním z těchto způsobů:
   - **Terminál:** `ev3 java`
   - **VS Code:** pravé tlačítko na kostce → **Install Java on the brick** → **Install**
   - **IntelliJ IDEA:** okno EV3 → **Brick** → **Install Java** → **Install**
3. Počkej. Stáhne se 115 MB, na kostku se pošle jen 19 MB. Kostka si pak připraví archiv tříd, díky kterému Java startuje rychleji. Trvá to několik minut, přes Bluetooth nejdéle, kostku mezitím nevypínej. Když už kostka Javu má, nic se nenahrává (`ev3 java --force` ji nainstaluje znovu).
4. Vyzkoušej ji, třeba programem z `ev3 new`. Když Java chybí, spuštění programu to napíše.

Při aktualizaci systému Java na kostce zůstane. Stažený soubor si počítač nechá v `~/.ev3/java`, další kostka ho už nestahuje.

**Počítač bez internetu:** stáhni jinde [tento soubor](https://cdn.azul.com/zulu/bin/zulu8.98.0.201-ca-jdk8.0.514-linux_aarch32sf.tar.gz), přenes ho a nerozbalený ho zadej:

```bash
ev3 java zulu8.98.0.201-ca-jdk8.0.514-linux_aarch32sf.tar.gz
```

**Co se instaluje:** OpenJDK 8 od firmy Azul, přeložené přímo pro procesor EV3. Je zdarma pod licencí GPL-2.0 s výjimkou Classpath. Nástroj zkontroluje součet a vynechá části pro stolní počítač: okna (AWT, Swing), tisk, zvuk počítače, CORBA a webové služby. Novější Java pro procesor EV3 není.

Kdo má Java SE Embedded 8 od Oracle (verzi SoftFP), může ji použít dál. V její složce spustí `bin/jrecreate --profile compact2 --vm client --dest ejre` a pak `ev3 java ejre`.

## 10. Co se děje na kostce

Program spuštěný z počítače převezme displej i tlačítka stejně jako program z menu. Podržením Back ho zastavíš i na kostce. Nový program vždy ukončí ten předchozí. Po skončení se motory zastaví a porty vrátí do původního stavu.

Když zavřeš editor, program na kostce skončí. Když se jen přeruší spojení, robot jede dál.

## 11. Omezení

- Na macOS nejde Bluetooth, protože ho tam Python nepodporuje. USB a Wi-Fi fungují.

## 12. Když to nejde

| Problém | Řešení |
| :--- | :--- |
| `no brick was found` | Zkontroluj kabel nebo párování. `ev3 status` ukáže známé kostky. |
| `does not know this computer` | Připoj se jednou kabelem nebo přes Bluetooth. |
| Bluetooth se nepřipojí | Odeber kostku ve Windows i na kostce a spáruj je znovu. |
| `is chosen but not connected` | Je vybraná jiná kostka. Použij `ev3 use auto`. |
| nic nepomáhá | `ev3 quit` ukončí proces na pozadí, další příkaz ho spustí znovu. Záznam je v `~/.ev3/daemon.log`, na kostce v `/run/ev3/link.log`. |

Zapomenout všechny počítače může kostka příkazem `ev3link forget`.
