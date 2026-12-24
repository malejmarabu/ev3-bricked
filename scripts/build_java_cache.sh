#!/usr/bin/env bash
# Builds the archive of Java classes (classes.jsa), which makes Java start much
# faster: the JVM maps the prepared classes instead of reading and checking jars.
#
# usage: build_java_cache.sh <rootfs>
#
# The archive is valid only for the same paths and times of the jars as on the
# brick, so it is made in the finished rootfs, by the Java of the brick running in
# qemu-arm, which sees the rootfs under its final path.
set -euo pipefail

rootfs="$(cd "${1:?directory of the rootfs}" && pwd)"
home=/home/root/bricked
list="$(mktemp)"; log="$(mktemp)"; trap 'rm -f "$log" "$list"' EXIT
# classes of Java that programs use (see CLASSES in system/ev3classes/test), and our whole API
cat "$(dirname "${BASH_SOURCE[0]}")/java-classes.txt" > "$list"
unzip -Z1 "$rootfs$home/lib/bricked.jar" '*.class' | sed 's/\.class$//' >> "$list"
jre="$(readlink -f "$rootfs$home/jre")"
jre="$home/${jre##*/}"

rm -f "$rootfs$jre"/lib/arm/client/classes.jsa
options=(--mount); [[ $EUID -eq 0 ]] || options+=(--user --map-root-user)
unshare "${options[@]}" bash -s "$rootfs" "$home" "$jre" "$list" >"$log" 2>&1 <<'NS' || { cat "$log" >&2; exit 1; }
set -e
mount --make-rprivate /
mount --bind "$1" /mnt
exec 3<"$4"
mount -t tmpfs tmpfs /home
mkdir -p "$2"
mount --bind "/mnt$2" "$2"
cat <&3 > /home/classes
java=(qemu-arm -L /mnt "$3/bin/java" "-Xbootclasspath/a:$2/lib/bricked.jar")
"${java[@]}" -Xshare:dump -XX:SharedClassListFile=/home/classes
"${java[@]}" -Xshare:on -version
NS
grep -E 'Loading classes|Preload Warning' "$log" | sort | uniq -c | sort -rn | head -5 || true
ls -l "$rootfs$jre/lib/arm/client/classes.jsa"
