#!/usr/bin/env bash
# Builds the API and the tools for the computer and tests them, without a brick. Also on GitHub.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

# Runs functions at the same time and shows their output one after another.
together() {
    local name failed=0
    declare -A jobs
    for name; do
        ( set -e; "$name" ) >"$out/$name.txt" 2>&1 &
        jobs[$name]=$!
    done
    for name; do
        wait "${jobs[$name]}" || failed=1
        echo "--- $name"
        cat "$out/$name.txt"
    done
    return $failed
}

# only the library, "build.sh native" also downloads and builds BlueZ
library() {
    cmake -S system/libev3core -B build/libev3core -DCMAKE_C_COMPILER=arm-linux-gnueabi-gcc -DCMAKE_CXX_COMPILER=arm-linux-gnueabi-g++ >/dev/null
    cmake --build build/libev3core -j"$(nproc)"
    install -D -m 0755 build/libev3core/libev3core.so build/lib/libev3core.so
}

java_api() { ./build.sh java; }

# ev3link for this computer, with checks of memory
link() {
    printf '%s\n' system/ev3link/main.cpp system/libev3core/src/*.cpp |
        xargs -P "$(nproc)" -I{} sh -c 'g++ -std=c++20 -include cstdlib -fsanitize=address,undefined -Isystem/libev3core/include "-DEV3_SYS_CLASS=(std::string(std::getenv(\"EV3_SYS\") ? std::getenv(\"EV3_SYS\") : \"/sys/class\")+\"/\")" -c "$1" -o "$2/$(basename "$1").o"' _ {} "$out"
    g++ -fsanitize=address,undefined "$out"/*.o -lpthread -lutil -o "$out/ev3link"
}

regulator() { # of the motors, with models of them
    local drivers=drivers/lego-linux-drivers
    [[ -f $drivers/test/regulator.c ]] || { echo "the drivers are not here, the regulator is not tested"; return 0; }
    gcc -O2 -Wall -I$drivers/include $drivers/test/regulator.c -lm -o "$out/regulator"
    "$out/regulator"
}

pru() { # the firmware of PRU1 instruction by instruction, with models of the motors
    local drivers=drivers/lego-linux-drivers source=firmware/pru-firmware/ev3-pru1
    [[ -f $drivers/test/pru.c ]] || { echo "the drivers are not here, the firmware is not tested"; return 0; }
    [[ ! -d $source ]] || cmp $source/ev3_pru_motor.h $drivers/include/ev3_pru_motor.h
    gcc -O2 -Wall -I$drivers/include -I$drivers/ev3 $drivers/test/pru.c -lm -o "$out/pru"
    "$out/pru" $drivers/ev3/firmware/ev3-pru1.fw
}

loading() { # how the menu finds out that a program has started
    g++ -std=c++20 -Wall -Isystem/ev3-menu/include system/ev3-menu/test/watch.cpp -o "$out/watch"
    "$out/watch"
}

tool() { python3 tools/test.py "$out/ev3link" "$out/ev3.pyz"; }
programs() { python3 tools/test_run.py "$out/ev3link" "$out/ev3.pyz"; }
drive() { python3 tools/test_drive.py "$out/ev3link"; }
java_runtime() { python3 tools/test_java.py; }
debugger() { python3 tools/test_debug.py "$out/ev3link" "$out/ev3.pyz" python gone; }

extension() { # with a brick that disappears
    command -v node >/dev/null || { echo "no node here, the extension is not tested"; return 0; }
    export EV3_HOME="$out/home" EV3_ADDRESS=usb=127.0.0.1:24118 EV3LINK_PORT=24117 EV3LINK_INTERFACE=lo EV3LINK_RUN="$out/run" EV3LINK_FB="$out/fb" EV3LINK_KEYS="$out/keys" EV3LINK_HOME="$out/programs"
    mkdir -p "$out"/{home,run,programs}
    head -c $((178 * 128 * 4)) /dev/zero >"$out/fb"
    "$out/ev3link" 2>"$out/link.log" &
    local result=0
    node tools/test_vscode.js "$out/ev3.pyz" $! "$out/ev3link" || result=1
    python3 "$out/ev3.pyz" quit
    return $result
}

together library java_api link
together regulator pru
loading   # it measures how much of the processor a program uses, so nothing else runs at the same time
EV3_IDEA="${EV3_IDEA:-none}" tools/build.sh "$out"
together tool programs drive java_runtime debugger extension
