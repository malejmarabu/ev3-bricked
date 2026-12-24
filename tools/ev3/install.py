"""Installs the command ev3 for this user and the extensions for the editors that are here.

usage: python install.py [--no-editors]
"""
import os
import pathlib
import shutil
import subprocess
import sys

here = pathlib.Path(__file__).resolve().parent
target = pathlib.Path.home() / ".ev3" / "bin"
target.mkdir(parents=True, exist_ok=True)
if (target / "ev3.pyz").exists():  # a new version replaces the running one
    subprocess.run([sys.executable, str(target / "ev3.pyz"), "quit"])
for name in ("ev3.pyz", "ev3.cmd", "ev3"):
    shutil.copy(here / name, target / name)
    if os.name != "nt":
        (target / name).chmod(0o755)
print(f"ev3 is in {target}")

if os.name == "nt":
    import winreg

    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment", 0, winreg.KEY_READ | winreg.KEY_WRITE) as key:
        try:
            path, kind = winreg.QueryValueEx(key, "Path")
        except OSError:
            path, kind = "", winreg.REG_EXPAND_SZ
        if str(target).lower() not in [p.lower().rstrip("\\") for p in path.split(";")]:
            winreg.SetValueEx(key, "Path", 0, kind, f"{path.rstrip(';')};{target}".lstrip(";"))
            print("added to PATH, open a new terminal to use the command ev3")
else:
    folder = pathlib.Path.home() / ".local" / "bin"
    folder.mkdir(parents=True, exist_ok=True)
    command = folder / "ev3"
    if command.is_symlink() or not command.exists():
        command.unlink(missing_ok=True)
        command.symlink_to(target / "ev3")
        print(f"the command is {command}")

if "--no-editors" not in sys.argv:
    package = here / "ev3-vscode.vsix"
    code = shutil.which("code")
    if code and package.exists():
        # VS Code does not open a package in a network folder, which WSL folders are in Windows
        copy = target / package.name
        shutil.copy(package, copy)
        done = subprocess.run([code, "--install-extension", str(copy), "--force"], cwd=pathlib.Path.home())
        copy.unlink()
        if done.returncode:
            sys.exit(f"VS Code did not install {package}")
    if (here / "ev3-intellij.zip").exists():
        print(f"IntelliJ IDEA: Settings > Plugins > gear > Install Plugin from Disk > {here / 'ev3-intellij.zip'}")
