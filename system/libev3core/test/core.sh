#!/usr/bin/env bash
# Tests of libev3core on a computer, with the sanitizers of the compiler.
#
# usage: core.sh [picture.pbm]
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
sources=()
for f in "$here"/../src/*.cpp; do [[ "$f" == */display.cpp ]] || sources+=("$f"); done

for kind in address,undefined thread; do
    g++ -std=c++20 -g -O1 -Wall -Wextra "-fsanitize=$kind" -I "$here/../include" \
        "$here/core.cpp" "${sources[@]}" -o "$work/$kind" -pthread &
done
g++ -std=c++20 -O2 -I "$here/../include" "$here/connection.cpp" "${sources[@]}" "$here/../src/display.cpp" -o "$work/connection" -pthread &
wait

# an own /sys in a separate namespace, root is not needed
for kind in address,undefined thread; do
    echo "== $kind"
    unshare -rm bash -c 'mount -t tmpfs none /sys && mkdir /sys/class && exec "$@"' - \
        env UBSAN_OPTIONS=halt_on_error=1 setarch -R "$work/$kind" "$@"
done
echo "== connection"
"$work/connection"
