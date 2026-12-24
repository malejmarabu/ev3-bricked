"""New projects"""

import json
import pathlib
import re
import shutil

from . import build
from .link import LinkError

PYTHON = '''#!/usr/bin/%s
from ev3core import *

Display.text(10, 10, "Hello from %s!")
Display.update()
Sound.beep()

print("Battery: %%d %%%%" %% Battery.percentage())
print("Press a button on the brick")
Buttons.wait()
'''

JAVA = '''import dev.bricked.*;

public class Main {
    public static void main(String[] args) {
        Display.text(10, 10, "Hello from %s!");
        Display.update();
        Sound.beep();

        System.out.println("Battery: " + Battery.getPercentage() + " %%");
        System.out.println("Press a button on the brick");
        Buttons.await();
    }
}
'''

CPP = '''#include <ev3/ev3.hpp>
#include <iostream>

int main() {
    ev3::Display::text(10, 10, "Hello from %s!");
    ev3::Display::update();
    ev3::Sound::beep();

    std::cout << "Battery: " << ev3::Battery::percentage() << " %%\\n"
              << "Press a button on the brick" << std::endl;
    ev3::Buttons::wait();
}
'''

LANGUAGES = ("python", "micropython", "java", "cpp")

IML = '''<?xml version="1.0" encoding="UTF-8"?>
<module type="JAVA_MODULE" version="4">
  <component name="NewModuleRootManager" inherit-compiler-output="true">
    <exclude-output />
    <content url="file://$MODULE_DIR$">
      <sourceFolder url="file://$MODULE_DIR$/src" isTestSource="false" />
    </content>
    <orderEntry type="inheritedJdk" />
    <orderEntry type="sourceFolder" forTests="false" />
    <orderEntry type="module-library">
      <library name="bricked">
        <CLASSES>
          <root url="jar://$MODULE_DIR$/lib/bricked.jar!/" />
        </CLASSES>
        <JAVADOC />
        <SOURCES />
      </library>
    </orderEntry>
  </component>
</module>
'''

MODULES = '''<?xml version="1.0" encoding="UTF-8"?>
<project version="4">
  <component name="ProjectModuleManager">
    <modules>
      <module fileurl="file://$PROJECT_DIR$/{0}.iml" filepath="$PROJECT_DIR$/{0}.iml" />
    </modules>
  </component>
</project>
'''


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def create(language, folder):
    folder = pathlib.Path(folder).absolute()
    if language not in LANGUAGES:
        raise LinkError(f"unknown language {language}, use one of: {', '.join(LANGUAGES)}")
    if folder.exists() and any(folder.iterdir()):
        raise LinkError(f"{folder} is not empty")
    name = re.sub(r"[^\w.-]", "-", folder.name)
    sdk = build.sdk()
    editor = {}
    if language in ("python", "micropython"):
        main = "main.py"
        write(folder / main, PYTHON % ("micropython" if language == "micropython" else "python3", name))
        # Pylance and PyCharm find the module there. The brick has its own one.
        (folder / "typings").mkdir()
        shutil.copy(sdk / "python" / "ev3core.py", folder / "typings")
        editor = {"python.analysis.extraPaths": ["typings"]}
    elif language == "java":
        main = "Main"
        write(folder / "src" / "Main.java", JAVA % name)
        (folder / "lib").mkdir()
        shutil.copy(sdk / "java" / "bricked.jar", folder / "lib")
        editor = {"java.project.sourcePaths": ["src"], "java.project.referencedLibraries": ["lib/**/*.jar"]}
        write(folder / f"{name}.iml", IML)
        write(folder / ".idea" / "modules.xml", MODULES.format(name))
    else:
        main = "main.cpp"
        write(folder / main, CPP % name)
        editor = {"C_Cpp.default.includePath": ["${workspaceFolder}/**", (sdk / "include").as_posix()], "C_Cpp.default.cppStandard": "c++20"}
    write(folder / build.PROJECT, json.dumps({"name": name, "main": main}, indent=2) + "\n")
    write(folder / ".vscode" / "settings.json", json.dumps(editor, indent=2) + "\n")
    return folder
