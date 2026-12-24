#!/usr/bin/env bash
# Tests the classes of the sensors, then runs the sample programs on this computer with a simulated brick (the directory
# simulator) and saves pictures of their screens.
#
# usage: run-samples.sh <output of build_java.sh> <directory for the pictures>
set -euo pipefail

java="$(cd "${1:?output of build_java.sh}" && pwd)"
pictures="$(mkdir -p "${2:?directory for the pictures}" && cd "$2" && pwd)"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
javac --release 8 -Xlint:-options -cp "$java/bricked.jar" -d "$work/simulator" \
    "$here"/simulator/dev/bricked/internal/io/*.java

mkdir "$work/api" && (cd "$work/api" && jar xf "$java/bricked.jar")
javac -cp "$java/bricked.jar" -d "$work/sensors" "$here/computer/SensorTest.java"
java -cp "$work/sensors:$java/bricked.jar" SensorTest "$work/api/dev/bricked/hardware/sensor" > "$work/sensors.log" 2>&1 ||
    { grep -v '^ok' "$work/sensors.log"; exit 1; }
tail -n 1 "$work/sensors.log"

run() { # run <sample> <buttons> <times of pictures> [command during the run]
    # OPTIONS for Java, CODE expected besides 0, LIMIT seconds
    mkdir -p "$work/$1"
    (
        cd "$work/$1" # PilotParams saves its file here
        timeout "${LIMIT:-90}" java ${OPTIONS:-} -Djava.awt.headless=true "-Dsim.keys=$2" "-Dsim.shots=$3" "-Dsim.out=$pictures/${1//\//-}" \
            -cp "$work/simulator:$java/bricked.jar:$java/samples/$1.jar" "dev.bricked.samples.${1//\//.}" > log 2>&1 &
        program=$!
        [[ -z "${4:-}" ]] || eval "$4" > extra 2>&1
        wait $program
    ) && code=0 || code=$?
    # every sample must end by itself with all motors stopped
    if [[ $code == 0 || $code == "${CODE:-0}" ]] && ! grep -qE "Exception|Error|${BAD:-RUNNING}" "$work/$1/log"; then echo "ok    $1"
    else echo "FAIL  $1 ($code)"; cat "$work/$1/log"; fi
    sed 's/^/      /' "$work/$1/log" | grep SIM || :
    [[ ! -f "$work/$1/extra" ]] || sed 's/^/      /' "$work/$1/extra"
}

{
    run HelloWorld "2500:enter" "2000" &
    run GraphicsTest "800:enter 2000:enter 3000:enter 4000:enter 5000:enter 6000:enter 8000:esc" "1500 2500 3500 4500 5500 7000" &
    run MotorStudio "800:enter 1500:right+900 2800:down 3200:down 3600:down 4000:down 4400:enter 4800:left+700 6500:esc" "600 2200 6200" &
    run SensorStudio "800:enter 1500:down 1900:down 2300:enter 2700:enter 4000:esc" "1300 3600" &
    run Follow "800:enter 8000:esc" "600 5000" &
    run BumperCar "800:enter 12000:esc" "600 4000" &
    run Chassis "800:enter 9000:esc" "600 8500" &
    run PilotParams "800:enter 1200:right 1500:down 1800:left 2100:down 2400:left 3000:enter" "600 2800" '
        sleep 4.5; cat pilot.props' &
    run PilotTester "800:enter 60000:esc" "600 58000" &
    run SensorFilter "800:enter 6000:esc" "600 5500" &
    run Publish "800:enter 6000:esc" "600 3000" '
        sleep 3; curl -s http://127.0.0.1:8080/ | grep -c "<table"; curl -s http://127.0.0.1:8080/values' &
    run MapTest "800:enter 40000:esc" "600 4000 12000 38000" &
    run MCLTest "800:enter 3000:enter 4000:enter 5000:enter 6000:enter 7000:enter 8000:enter 9000:enter 11000:esc" "600 1200 4500 10500" &
    wait
    # The samples of leJOS. MapTest and MCLTest wait for its program on a computer.
    run original/HelloWorld "2500:enter 4000:esc" "2000" &
    # some never end or leave the motors to the menu, they only must not fail
    CODE=124 LIMIT=40 run original/GraphicsTest "800:enter 2000:enter 3000:enter 4000:enter 5000:enter 6000:enter 7000:enter 8000:enter 9000:enter 10000:enter 11000:enter 12000:enter 14000:esc 16000:esc 20000:esc" "1500 5500" &
    run original/MotorStudio "1500:right 3000:esc 5000:esc" "1000" &
    run original/SensorStudio "1500:enter 3000:enter 4000:esc 5500:esc" "1300 2500" &
    run original/Follow "800:enter 8000:esc" "3000" &
    CODE=1 run original/BumperCar "800:enter 9000:enter 12000:esc" "3000" &
    BAD=Exception OPTIONS=-Dsim.swap=true run original/RcChassis "9000:esc+300" "5000" &
    run original/PilotParams "800:enter 1800:enter 2800:enter 3800:enter 4800:enter 5800:enter 7000:esc" "600" &
    BAD=Exception CODE=124 LIMIT=60 run original/PilotTester "800:enter 60000:esc" "600" &
    BAD=Exception CODE=124 LIMIT=60 run original/TestPilot "800:enter 2000:enter 3000:enter 60000:esc" "600" &
    run original/Publish "6000:esc" "3000" &
    run original/SensorFilter "6000:esc+500" "3000" &
    wait
} | tee "$work/result"
! grep -q '^FAIL' "$work/result"
