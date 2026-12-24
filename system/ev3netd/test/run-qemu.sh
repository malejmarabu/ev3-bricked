#!/usr/bin/env bash
# Tests ev3netd in QEMU against a simulated computer, access point and second brick.
#
# usage: run-qemu.sh <zImage> <ev3-mock.dtb> <rootfs> [usb|wifi|bt|menu|sound]...
#
# Every test also needs MENU (the program ev3menu) and CORE (the directory of
# libev3core.so). SHOTS is a directory for the pictures of the screens.
#
# The kernel is the one of the driver tests with these options built in: NET_NS,
# USB_DUMMY_HCD, USB_CONFIGFS_{NCM,RNDIS,ECM,ACM}, USB_NET_{CDC_NCM,CDCETHER,RNDIS_HOST},
# USB_ACM, MAC80211_HWSIM, BT_HCIUART_H4, BRIDGE. <rootfs> is a staging directory.
# TEST_TOOLS is a directory with usr/sbin/hostapd and usr/bin/btvirt for armel
# (Debian packages hostapd and bluez-test-tools). The test bt can run only once at a time.
set -euo pipefail

[[ $# -ge 3 ]] || { sed -n '4,12s/^# \{0,1\}//p' "$0"; exit 2; }
zimage=$1 dtb=$2 rootfs=$3; shift 3
tests=("$@"); [[ ${#tests[@]} -gt 0 ]] || tests=(usb wifi bt)
here="$(cd "$(dirname "$0")" && pwd)"
: "${TEST_TOOLS:?directory with hostapd and btvirt}"
tmp="$(mktemp -d)"
jobs_to_stop=()
trap 'for p in "${jobs_to_stop[@]}"; do kill "$p" 2>/dev/null || :; done; rm -rf "$tmp"' EXIT

root="$tmp/root"; mkdir "$root"
(cd "$rootfs" && tar cf - --exclude=./home --exclude=./dev --exclude=./lib/modules --exclude=./etc/shadow \
    --exclude=./usr/lib/libev3\* --exclude=./lib/libev3\* --exclude=./lib/firmware .) | tar xf - -C "$root"
mkdir -p "$root"/{dev,proc,sys,tmp,run,home/root,nettest}
printf 'root::10933:0:99999:7:::\n' > "$root/etc/shadow"
install -m 0755 "$here/../build/ev3netd" "$root/usr/bin/ev3netd"
install -m 0755 "$TEST_TOOLS/usr/sbin/hostapd" "$root/usr/sbin/"
cp "$here"/guest/* "$root/nettest/"
cp -r "$here/../../../tools/ev3/ev3tool" "$root/nettest/"
install -m 0755 "$here/../../ev3link/build/ev3link" "$root/usr/bin/ev3link"
"${CROSS_COMPILE:-arm-linux-gnueabi-}gcc" -static -O2 -Wall -o "$root/usr/bin/hciattach" "$here/hciattach.c"
if [[ -n "${CORE:?directory of libev3core.so}" ]]; then
    cp "$CORE"/libev3core.so* "$root/usr/lib/"
    install -m 0755 "${MENU:?}" "$root/usr/bin/ev3menu"
    "${CROSS_COMPILE:-arm-linux-gnueabi-}g++" -std=c++20 -O2 -Wall -I"$here/../../libev3core/include" \
        -o "$root/usr/bin/soundtest" "$here/soundtest.cpp" -L"$CORE" -lev3core
fi
cat > "$root/init" <<'INIT'
#!/bin/sh
mount -t proc proc /proc; mount -t sysfs sysfs /sys; mount -t devtmpfs dev /dev; mount -t tmpfs tmpfs /run
for t in $(cat /proc/cmdline); do case $t in nettest=*) sh /nettest/${t#nettest=}.sh;; esac; done 2>&1
sync; reboot -f
INIT
chmod 755 "$root/init"
(cd "$root" && find . | cpio --quiet -o -H newc -R 0:0) | gzip -1 > "$tmp/initrd.gz"

vm() { # vm <guest script> <serial port for Bluetooth>
    timeout "${TIMEOUT:-900}" qemu-system-arm -M versatilepb -m 256 -nographic -no-reboot \
        -kernel "$zimage" -dtb "$dtb" -initrd "$tmp/initrd.gz" -monitor none -audio none \
        -append "console=ttyAMA0 panic=-1 fw_devlink=off usbcore.authorized_default=1 loglevel=${LOGLEVEL:-3} mac80211_hwsim.radios=2 nettest=$1" \
        -serial stdio -serial null -serial "$2" </dev/null | tr -d '\r' > "$tmp/$1.log"
}

btvirt() {
    rm -f /tmp/bt-server-{bredr,bredrle,le,amp,mon} # of a previous run
    qemu-arm -L "$rootfs" "$TEST_TOOLS/usr/bin/btvirt" -s >"$tmp/btvirt.log" 2>&1 &
    jobs_to_stop+=($!)
    for _ in {1..50}; do [[ -S /tmp/bt-server-bredrle ]] && break; sleep 0.1; done
    python3 "$here/h4proxy.py" /tmp/bt-server-bredrle "$tmp/bt-a" "$tmp/bt-b" &
    jobs_to_stop+=($!)
    for _ in {1..50}; do [[ -S "$tmp/bt-b" ]] && return; sleep 0.1; done
    echo "btvirt does not run"; cat "$tmp/btvirt.log"; return 1
}

logs=() pids=()
for t in "${tests[@]}"; do
    case $t in
    usb|wifi|menu|sound) vm "$t" null & pids+=($!); logs+=("$t") ;;
    bt)
        btvirt
        vm $t-a "unix:$tmp/bt-a" & pids+=($!)
        vm $t-b "unix:$tmp/bt-b" & pids+=($!)
        logs+=($t-a $t-b) ;;
    esac
done
wait "${pids[@]}" || :
status=0
for l in "${logs[@]}"; do
    echo "=== $l"; grep -v '^SHOT ' "$tmp/$l.log"
    [[ -z "${SHOTS:-}" ]] || python3 "$here/shots.py" "$SHOTS" < "$tmp/$l.log"
    grep -q '^RESULT 0 failures' "$tmp/$l.log" || status=1
done
exit $status
