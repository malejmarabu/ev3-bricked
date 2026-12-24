#!/usr/bin/env bash
# Tests the Java API in QEMU with the simulated brick.
#
# usage: run-qemu.sh <zImage> <ev3-mock.dtb> <rootfs> [more programs.jar]...
#
# The kernel is the one of system/ev3netd/test. These variables say where the
# parts are: JAVA output of build_java.sh, CORE directory of libev3core.so,
# NATIVE directory of libev3native.so, JRUN the launcher, JRE the Java itself.
#
# CLASSES=1 also prints all loaded classes, the source of scripts/java-classes.txt.
# BENCH=1 only measures how long a program starts. The simulated processor then
# runs 250 million instructions per second, so the result is always the same.
# OPTIONS is a file with options of the JVM to compare, one set on a line.
set -euo pipefail

[[ $# -ge 3 ]] || { sed -n '4,13s/^# \{0,1\}//p' "$0"; exit 2; }
zimage=$1 dtb=$2 rootfs=$3; shift 3
here="$(cd "$(dirname "$0")" && pwd)"
: "${JRE:=$here/../../../rootfs_overlay/home/root/bricked/jre}"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

root="$tmp/root"; mkdir "$root"
(cd "$rootfs" && tar cf - --exclude=./home --exclude=./dev --exclude=./lib/modules --exclude=./lib/firmware \
    --exclude=./lib/libev3\* .) | tar xf - -C "$root"
b="$root/home/root/bricked"
mkdir -p "$root"/{dev,proc,sys,tmp,run,jtest/classes} "$b"/{lib,bin}
cp "$here"/guest/* "$root/jtest/"
jre="$(readlink -f "$JRE")"
cp -a "$jre" "$b/"; ln -s "${jre##*/}" "$b/jre"
cp "$JAVA"/*.jar "$b/lib/"
cp "$NATIVE/libev3native.so" "$CORE"/libev3core.so* "$root/usr/lib/"
install -m 0755 "$JRUN" "$b/bin/jrun"
install -m 0755 "$here/../../ev3netd/build/ev3netd" "$root/usr/bin/"
for jar; do # the original samples have the same names as the new ones
    name="${jar##*/}"; [[ "$jar" != */original/* ]] || name="original-$name"
    cp "$jar" "$root/jtest/$name"
done
[[ -z "${OPTIONS:-}" ]] || cp "$OPTIONS" "$root/jtest/options"

javac --release 8 -Xlint:-options -cp "$JAVA/bricked.jar" -d "$root/jtest/classes" "$here"/*.java

"$here/../../../scripts/build_java_cache.sh" "$root"
rm -f "$root/init"; install -m 0755 "$here/guest/init" "$root/init"
(cd "$root" && find . | cpio --quiet -o -H newc -R 0:0) | gzip -1 > "$tmp/initrd.gz"
timeout "${TIMEOUT:-400}" qemu-system-arm -M versatilepb -m 256 -nographic -no-reboot -monitor none -audio none \
    -kernel "$zimage" -dtb "$dtb" -initrd "$tmp/initrd.gz" \
    ${BENCH:+-icount shift=2,sleep=off} \
    -append "console=ttyAMA0 panic=-1 fw_devlink=off loglevel=${LOGLEVEL:-3} ${BENCH:+only=bench} ${CLASSES:+only=classes}" </dev/null | tr -d '\r' | tee "$tmp/log"
[[ -z "${BENCH:-}" ]] || exit 0
[[ $(grep -c '^RESULT 0 failures' "$tmp/log") == 1 ]] && ! grep -q '^FAIL' "$tmp/log"
