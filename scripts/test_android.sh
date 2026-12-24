#!/usr/bin/env bash
# Tests the app for Android on this computer, also with the real ev3link and simulated motors.
# "serve" only starts the simulated brick, the emulator finds it at 10.0.2.2:26018.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out="$(mktemp -d)"
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$out"' EXIT
mkdir -p "$out"/{run,programs,sys}
head -c $((178 * 128 * 4)) /dev/zero | tr '\0' '\377' >"$out/fb"

printf '%s\n' system/ev3link/main.cpp system/libev3core/src/*.cpp | xargs -P "$(nproc)" -I{} sh -c \
    'g++ -std=c++20 -O1 -include cstdlib -Isystem/libev3core/include "-DEV3_SYS_CLASS=(std::string(std::getenv(\"EV3_SYS\"))+\"/\")" -c "$1" -o "$2/$(basename "$1").o"' _ {} "$out"
g++ "$out"/*.o -lpthread -lutil -o "$out/ev3link"
echo EV3 >"$out/name"
export EV3LINK_HOSTNAME="$out/name"
export EV3LINK_RUN="$out/run" EV3LINK_KEYS="$out/keys" EV3LINK_HOME="$out/programs" EV3LINK_INTERFACE=lo EV3LINK_PORT=26017 EV3LINK_FB="$out/fb" EV3_SYS="$out/sys"
export PYTHONPATH="$PWD/system/libev3core/bindings/python"
python3 tools/motors.py "$out/sys" >/dev/null &
sleep 1
"$out/ev3link" 2>"$out/log" &
sleep 0.5
if [[ "${1:-}" == serve ]]; then
    echo "the brick is ready, its files are in $out"
    wait
fi
cd tools/android
# the test measures the delay of the connection, so nothing else is built at the same time
test_status=0
EV3_TEST_PORT=26018 ./gradlew --console=plain testDebugUnitTest || test_status=$?
if [[ $test_status != 0 ]]; then
    # the report has the message of the failed assertion, the log from Gradle only its place
    grep -ho '<failure[^>]*>' app/build/test-results/testDebugUnitTest/*.xml || true
    exit "$test_status"
fi
./gradlew --console=plain lintRelease "$@"
grep -ho 'latency .* ms' app/build/test-results/testDebugUnitTest/*.xml || true
