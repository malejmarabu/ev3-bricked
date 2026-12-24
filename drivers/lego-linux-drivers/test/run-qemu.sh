#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Runs the driver tests in QEMU with the simulated EV3 peripherals.
#
# usage: run-qemu.sh <zImage> <ev3-mock.dtb> <rootfs> [test names]
#
# The kernel needs CONFIG_ARCH_VERSATILE and CONFIG_LEGOEV3_MOCK, the dtb is built
# from ev3-mock.dts. A copy of the rootfs is used as the initramfs. The test
# "python" runs ev3core.py and gets more memory, because Python is a part of it.
set -eu

[ $# -ge 3 ] || { sed -n '3,9s/^# \{0,1\}//p' "$0"; exit 2; }
zimage=$1 dtb=$2 rootfs=$3 tests=${4:-}
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
sensor=
trap '[ -z "$sensor" ] || kill "$sensor" 2>/dev/null || :; rm -rf "$tmp"' EXIT

add=$tmp/add
mkdir -p "$add/drvtest"
"${CROSS_COMPILE:-arm-linux-gnueabi-}gcc" -static -O2 -Wall -Wno-format-truncation \
	-pthread -o "$add/drvtest/drvtest" "$here/drvtest.c"
cp "$here/libtest.py" "$add/drvtest/"
python3 - "$add/drvtest/tone.raw" <<'PY2'
import math, struct, sys
open(sys.argv[1], "wb").write(b"".join(
    struct.pack("<h", int(12000 * math.sin(i * 0.17))) for i in range(16000)))
PY2
cat > "$add/drvtest/init" <<INIT
#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin HOME=/root
mount -t proc proc /proc; ifconfig lo up
mount -t sysfs sysfs /sys
mount -t devtmpfs dev /dev
mount -t tmpfs tmpfs /tmp
cp /drvtest/tone.raw /tmp/
uname -r
grep -E 'MemTotal|MemFree|MemAvailable|Slab' /proc/meminfo
case "$tests" in
python)
	time python3 /drvtest/libtest.py
	time micropython /drvtest/libtest.py
	;;
*)
	/drvtest/drvtest $tests
	;;
esac
dmesg | grep -E 'WARNING|BUG|Oops|possible|inconsistent|ODEBUG'
sync
reboot -f
INIT
chmod 755 "$add/drvtest/init"
mkdir "$tmp/root"
if [ "$tests" = python ]; then
	memory=256
	parts=.
else
	memory=64
	parts="./bin ./sbin ./lib ./usr/bin/aplay ./usr/share/alsa"
	parts="$parts $(cd "$rootfs" && echo ./usr/lib/libasound*)"
fi
# shellcheck disable=SC2086
(cd "$rootfs" && tar cf - --exclude=./home --exclude=./dev --exclude=./lib/modules \
	--exclude=./lib/firmware $parts) | tar xf - -C "$tmp/root"
cp -a "$add/." "$tmp/root/"
mkdir -p "$tmp/root/dev" "$tmp/root/proc" "$tmp/root/sys" "$tmp/root/tmp"
ln -sf drvtest/init "$tmp/root/init"
(cd "$tmp/root" && find . | cpio --quiet -o -H newc -R 0:0) | gzip -1 > "$tmp/initrd.gz"

python3 "$here/uart_sensor.py" "$tmp/uart" "$tmp/sensor.log" &
sensor=$!
timeout "${TIMEOUT:-300}" qemu-system-arm -M versatilepb -m "${MEMORY:-$memory}" -nographic \
	-no-reboot -kernel "$zimage" -dtb "$dtb" \
	-initrd "$tmp/initrd.gz" \
	-append "console=ttyAMA0 panic=-1 fw_devlink=off loglevel=${LOGLEVEL:-4}" \
	-monitor none -audio none ${QEMU_ARGS:-} \
	-serial stdio -serial "unix:$tmp/uart,server=on,wait=off" \
	</dev/null | tee "$tmp/log"
[ "$tests" = python ] || { echo "--- sensor"; cat "$tmp/sensor.log"; }
grep -q '^RESULT 0 failures' "$tmp/log" && ! grep -q '^RESULT [1-9]' "$tmp/log"
