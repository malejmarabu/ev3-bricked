#!/usr/bin/env bash
# Installs what the debuggers of Java and C++ need into the rootfs given as the first argument.
#
# The Java of the brick has no libraries of the debugger. The ones of OpenJDK 8 work with it,
# because they use only the public interface of the JVM (JVMTI). The binaries come from Debian
# "armel", the checksums from its signed package indexes.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DL_DIR="${BUILD_DIR:-$ROOT_DIR/build}/dl"
STAGING="${1:?usage: $0 <rootfs>}"

fetch() {
    local sha256="$1" file="$DL_DIR/${2##*/}" url
    shift
    if [[ ! -f "$file" ]]; then
        echo "[debug] downloading ${file##*/}" >&2
        for url in "$@"; do
            curl -fsSL --retry 3 -o "$file.part" "$url" && break
        done
        mv "$file.part" "$file"
    fi
    if ! echo "$sha256  $file" | sha256sum -c --status; then
        echo "[debug] ERROR: checksum mismatch: $file (delete it and retry)" >&2
        return 1
    fi
    echo "$file"
}

mkdir -p "$DL_DIR"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

java="$(fetch d24e76cb4329fae254b5018e75232ed599299797b8d0c4e4ac57af758161459e \
    https://archive.debian.org/debian-security/pool/updates/main/o/openjdk-8/openjdk-8-jre-headless_8u332-ga-1~deb9u1_armel.deb)"
gdb="$(fetch 4eb384d27338ccfcc10a14b47197f3579f017f350fe8c878aa13850c155cfed8 \
    https://deb.debian.org/debian/pool/main/g/gdb/gdbserver_16.3-1_armel.deb \
    https://snapshot.debian.org/archive/debian/20261219T000000Z/pool/main/g/gdb/gdbserver_16.3-1_armel.deb)"
dpkg-deb -x "$java" "$work"
dpkg-deb -x "$gdb" "$work"

# A Java that is installed later (java.sh) takes them from here.
jre="$(readlink -f "$STAGING/home/root/bricked/jre" || true)"
for name in jdwp npt dt_socket; do
    install -D -m 0755 "$work/usr/lib/jvm/java-8-openjdk-armel/jre/lib/arm/lib$name.so" "$STAGING/usr/lib/ev3/jdwp/lib$name.so"
    [[ ! -d "$jre" ]] || install -m 0755 "$STAGING/usr/lib/ev3/jdwp/lib$name.so" "$jre/lib/arm/"
done
install -m 0755 "$work/usr/bin/gdbserver" "$STAGING/usr/bin/"
install -D -m 0644 "$ROOT_DIR/system/ev3link/debugger.py" "$STAGING/usr/lib/ev3/debugger.py"
