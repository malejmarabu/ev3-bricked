# 12 — Releasing on GitHub and in the stores

Everything can be prepared on a computer. You have to upload it yourself, because the accounts and passwords are yours.

The **names** that will be published are in one place in `tools/vscode/package.json`: `publisher` (the VS Code store account) and `repository` (the GitHub project). The project name is also in `tools/ev3/ev3tool/__init__.py`, and `make tools` checks that they match. The author of the IntelliJ IDEA plugin is in `tools/intellij/resources/META-INF/plugin.xml`.

## 1. Public source code

The public repository is a clean copy of the development tree, made by `scripts/public_tree.sh`. The development history contains Java from Oracle, which cannot be redistributed, so the script creates a copy without it, without the old history and without personal files, along with a copy of the kernel. If a path from this computer, a key or a build leftover remains in them, it fails:

```bash
scripts/public_tree.sh ../github
```

The code is published in two public repositories: `ev3-bricked` and `ev3-bricked-linux` (the kernel). The kernel and drivers are under GPL-2.0, so their source code must be public when you publish an image. At the end, the script prints the exact commands for uploading. Later changes are uploaded the same way: save them in the project, run the script again with the same folder, and follow the printed commands to add them to the copy's history. Push the kernel from that copy, not from the project: the project's history contains the computer name.

## 2. Release

Change the number in the `VERSION` file, describe the changes in `tools/vscode/CHANGELOG.md` and in the plugin's `change-notes`, and upload the changes to GitHub (section 1). Then create a tag in the copy. It must match the `VERSION` file; the bricks use it to recognize the new version:

```bash
git tag v1.0.0
git push origin v1.0.0
```

GitHub runs the tests, builds the system in an empty Debian and prepares a **draft release** with all the files (`.github/workflows/release.yml`). It takes dozens of minutes; you can follow the progress in the `Actions` tab. Only you can see the draft: download the image from it, try it on the brick and only then choose `Publish release`. From that moment on, the bricks offer it as an update.

To build the files without publishing a release, go to `Actions` → `release` → `Run workflow`. You will then find them at the bottom of the page for that run.

### On your own computer

```bash
git -c protocol.file.allow=always clone --recursive ../github/ev3-bricked /var/tmp/ev3-release
cd /var/tmp/ev3-release
mkdir -p build/.stamps && touch build/.stamps/firmware.stamp build/.stamps/bt_minimal.stamp   # PRU firmware and Bluetooth programs are already built
sudo make release
```

It builds from the clean copy once the commit is stored there. The image then matches the published code and does not contain any paths from your computer.

In `output/release` there is then:

| File | Purpose |
| :--- | :--- |
| `bricked-<version>.img.zip` | image for the SD card |
| `bricked-<version>.ev3update` | update without removing the card |
| `ev3-tool-<version>.zip` | the `ev3` command with its installer |
| `ev3-bricked-<version>.vsix` | extension for VS Code |
| `ev3-bricked-intellij-<version>.zip` | plugin for IntelliJ IDEA |
| `ev3-bricked-<version>.apk` | app for Android, when the Android SDK is installed on the computer |
| `SHA256SUMS` | checksums |

The card image is `.img`, not `.iso`: the brick does not boot from CD images.

## 3. VS Code Marketplace

1. Sign in at [marketplace.visualstudio.com/manage](https://marketplace.visualstudio.com/manage) and create a publisher. Its ID must be the same as `publisher`.
2. Choose `New extension` → `Visual Studio Code` and upload the `.vsix`. Later versions are uploaded through `Update`.

Cursor, VSCodium and others use [open-vsx.org](https://open-vsx.org). You can upload the same file there.

## 4. JetBrains Marketplace

1. Sign in at [plugins.jetbrains.com](https://plugins.jetbrains.com) and choose `Upload plugin`.
2. Upload the `.zip`, the `GPL-3.0` license and a link to the source code. Add a screenshot of an IDEA window with a connected brick, at least 1200 × 760 pixels.
3. A person at JetBrains reviews both the first version and updates, so they do not appear immediately.

The ID `dev.bricked.ev3` cannot be changed after the first upload.

## 5. Android app

Android installs a new version over the old one only when they have the same signature. Before the first release, therefore, generate your own key and keep a safe backup, because **a lost key cannot be replaced**:

```bash
keytool -genkeypair -keystore ~/ev3-android.jks -alias ev3 -keyalg RSA -keysize 4096 -validity 10000
export EV3_ANDROID_KEY=~/ev3-android.jks
read -rs EV3_ANDROID_PASSWORD && export EV3_ANDROID_PASSWORD
sudo --preserve-env=EV3_ANDROID_KEY,EV3_ANDROID_PASSWORD make release
```

Without a key, the app is signed with the test key of this computer. That is enough for testing, but not for a release. To have GitHub include the app as well, add two secrets to the project under `Settings` → `Secrets and variables` → `Actions`. Without them, the release is built without the app:

| Name | Contents |
| :--- | :--- |
| `EV3_ANDROID_KEY_BASE64` | the output of `base64 -w0 ~/ev3-android.jks` |
| `EV3_ANDROID_PASSWORD` | the password for the key |

For Google Play, you need a developer account and an `.aab` bundle, which `./gradlew bundleRelease` creates in `tools/android`.

## 6. Order

First the source code and the release on GitHub, then the stores. Their listings link to the project and their images come from GitHub.
