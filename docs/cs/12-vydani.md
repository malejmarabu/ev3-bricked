# 12 — Vydání na GitHubu a v obchodech

Všechno se dá připravit na počítači. Nahrát to musíš ty, protože účty a hesla jsou tvoje.

**Jména**, která se zveřejní, jsou na jednom místě v `tools/vscode/package.json`: `publisher` (účet v obchodě VS Code) a `repository` (projekt na GitHubu). Projekt je ještě v `tools/ev3/ev3tool/__init__.py`, shodu hlídá `make tools`. Autor pluginu do IDEA je v `tools/intellij/resources/META-INF/plugin.xml`.

## 1. Veřejný zdrojový kód

Tenhle repozitář se **nesmí** nahrát tak, jak je: v historii má Javu od Oracle, kterou nejde šířit. Skript vytvoří čistou kopii bez ní, bez historie a bez osobních souborů, a k ní kopii jádra. Když v nich zbude cesta z tohoto počítače, klíč nebo zbytek po překladu, skončí chybou:

```bash
scripts/public_tree.sh ../github
```

Na GitHubu založ dva prázdné veřejné projekty: `ev3-bricked` a `ev3-bricked-linux` (jádro). Jádro a ovladače jsou pod GPL-2.0, takže jejich zdrojový kód musí být veřejný, když zveřejníš obraz. Skript na konci vypíše přesné příkazy pro nahrání. Další změny se nahrávají stejně: ulož je v projektu, spusť skript znovu se stejnou složkou a on je přidá do historie kopie. Jádro nahrávej z té kopie, ne z projektu: v historii projektu je jméno počítače.

## 2. Vydání

Změň číslo v souboru `VERSION`, popiš novinky v `tools/vscode/CHANGELOG.md` a v `change-notes` pluginu a nahraj změny na GitHub (část 1). Potom v kopii vytvoř značku. Musí odpovídat souboru `VERSION`, kostky podle ní poznají novou verzi:

```bash
git tag v1.0.0
git push origin v1.0.0
```

GitHub pustí testy, sestaví systém v prázdném Debianu a připraví **koncept vydání** se všemi soubory (`.github/workflows/release.yml`). Trvá to desítky minut, průběh je v záložce `Actions`. Koncept vidíš jen ty: stáhni z něj obraz, vyzkoušej ho na kostce a teprve potom zvol `Publish release`. Od té chvíle ho kostky nabízejí jako aktualizaci.

Sestavit soubory bez vydání jde v `Actions` → `release` → `Run workflow`. Najdeš je pak dole na stránce toho běhu.

### Na vlastním počítači

```bash
git -c protocol.file.allow=always clone --recursive ../github/ev3-bricked /var/tmp/ev3-release
cd /var/tmp/ev3-release
mkdir -p build/.stamps && touch build/.stamps/firmware.stamp   # firmware PRU je už hotový
sudo make release
```

Sestavuje se z čisté kopie, až je v ní uložený commit. Obraz pak odpovídá zveřejněnému kódu a nejsou v něm cesty z tvého počítače.

V `output/release` pak je:

| Soubor | K čemu |
| :--- | :--- |
| `bricked-<verze>.img.zip` | obraz na kartu |
| `bricked-<verze>.ev3update` | aktualizace bez vyndání karty |
| `ev3-tool-<verze>.zip` | příkaz `ev3` s instalací |
| `ev3-bricked-<verze>.vsix` | rozšíření pro VS Code |
| `ev3-bricked-intellij-<verze>.zip` | plugin pro IntelliJ IDEA |
| `ev3-bricked-<verze>.apk` | aplikace pro Android, když je na počítači Android SDK |
| `SHA256SUMS` | kontrolní součty |

Obraz karty je `.img`, ne `.iso`: kostka ze souborů pro CD nestartuje.

## 3. Obchod VS Code

1. Přihlas se na [marketplace.visualstudio.com/manage](https://marketplace.visualstudio.com/manage) a vytvoř vydavatele. Jeho ID musí být stejné jako `publisher`.
2. Zvol `New extension` → `Visual Studio Code` a nahraj `.vsix`. Další verze se nahrávají přes `Update`.

Cursor, VSCodium a další používají [open-vsx.org](https://open-vsx.org). Nahrát se tam dá stejný soubor.

## 4. JetBrains Marketplace

1. Přihlas se na [plugins.jetbrains.com](https://plugins.jetbrains.com) a zvol `Upload plugin`.
2. Nahraj `.zip`, licenci `GPL-3.0` a odkaz na zdrojový kód. Přidej snímek okna IDEA s připojenou kostkou, aspoň 1200 × 760 bodů.
3. První verzi i aktualizace kontroluje člověk z JetBrains, takže se neobjeví hned.

Označení `dev.bricked.ev3` se po prvním nahrání už nedá změnit.

## 5. Aplikace pro Android

Android nainstaluje novou verzi přes starou jen tehdy, když mají stejný podpis. Před prvním vydáním si proto vyrob vlastní klíč a dobře ho zálohuj, **ztracený klíč se nedá nahradit**:

```bash
keytool -genkeypair -keystore ~/ev3-android.jks -alias ev3 -keyalg RSA -keysize 4096 -validity 10000
export EV3_ANDROID_KEY=~/ev3-android.jks
read -rs EV3_ANDROID_PASSWORD && export EV3_ANDROID_PASSWORD
sudo --preserve-env=EV3_ANDROID_KEY,EV3_ANDROID_PASSWORD make release
```

Bez něj se aplikace podepíše zkušebním klíčem tohoto počítače. To stačí na zkoušení, ne na vydání. Aby aplikaci přikládal i GitHub, vlož do projektu `Settings` → `Secrets and variables` → `Actions` dvě tajné hodnoty. Bez nich je vydání bez aplikace:

| Název | Obsah |
| :--- | :--- |
| `EV3_ANDROID_KEY_BASE64` | výstup `base64 -w0 ~/ev3-android.jks` |
| `EV3_ANDROID_PASSWORD` | heslo ke klíči |

 Do Google Play je potřeba vývojářský účet a balíček `.aab`, který vytvoří `./gradlew bundleRelease` v `tools/android`.

## 6. Pořadí

Nejdřív zdrojový kód a vydání na GitHubu, až potom obchody. Popisy v nich odkazují na projekt a obrázky se berou z GitHubu.
