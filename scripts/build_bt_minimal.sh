#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build}"
OVERLAY_DIR="${OVERLAY_DIR:-$ROOT_DIR/rootfs_overlay}"
DL_DIR="$BUILD_DIR/dl"
WORK_DIR="$BUILD_DIR/bt_build"
SYSROOT="$BUILD_DIR/bt_sysroot"

HOST_TRIPLET="arm-linux-gnueabi"
CC="${CC:-arm-linux-gnueabi-gcc}"
CXX="${CXX:-arm-linux-gnueabi-g++}"
STRIP="${STRIP:-arm-linux-gnueabi-strip}"
JOBS="${JOBS:-$(nproc)}"

# FORCE=1 rebuilds everything; downloads are kept, their checksums are verified.
if [[ "${FORCE:-0}" == "1" ]]; then
    rm -rf "${WORK_DIR:?}" "${SYSROOT:?}"
fi

mkdir -p "$DL_DIR" "$WORK_DIR" "$SYSROOT/usr/lib/pkgconfig"

fetch() {
    local url="$1"
    local sha256="$2"
    local file="$DL_DIR/$(basename "$url")"
    if [[ ! -f "$file" ]]; then
        echo "[bt-build] downloading $(basename "$url")..." >&2
        curl -fSL --retry 3 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    if ! echo "$sha256  $file" | sha256sum -c --status; then
        echo "[bt-build] ERROR: checksum mismatch: $file (delete it and retry)" >&2
        return 1
    fi
    echo "$file"
}

export PKG_CONFIG_PATH=""
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export CPPFLAGS="-I$SYSROOT/usr/include"
export CFLAGS="-Os -pipe -std=gnu11"
export LDFLAGS="-L$SYSROOT/usr/lib -L$OVERLAY_DIR/usr/lib -Wl,-rpath-link,$SYSROOT/usr/lib:$OVERLAY_DIR/usr/lib"

# 1. expat (shared libexpat.so.1 -> clean libtool linking for dbus)
if [[ ! -f "$SYSROOT/usr/lib/libexpat.so" ]]; then
    tb="$(fetch https://github.com/libexpat/libexpat/releases/download/R_2_6_4/expat-2.6.4.tar.xz \
        a695629dae047055b37d50a0ff4776d1d45d0a4c842cf4ccee158441f55ff7ee)"
    rm -rf "$WORK_DIR/expat-2.6.4"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/expat-2.6.4"
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --enable-shared --disable-static \
            --without-docbook --without-xmlwf --without-examples --without-tests CC="$CC"
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
        rm -f "$SYSROOT"/usr/lib/*.la
    )
fi

# 2. zlib (static only)
if [[ ! -f "$SYSROOT/usr/lib/libz.a" ]]; then
    tb="$(fetch https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz \
        9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23)"
    rm -rf "$WORK_DIR/zlib-1.3.1"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/zlib-1.3.1"
        CHOST="$HOST_TRIPLET" CC="$CC" ./configure --prefix=/usr --static
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
        rm -f "$SYSROOT"/usr/lib/*.la
    )
fi

# 3. libffi (static only)
if [[ ! -f "$SYSROOT/usr/lib/libffi.a" ]]; then
    tb="$(fetch https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz \
        b0dea9df23c863a7a50e825440f3ebffabd65df1497108e5d437747843895a4e)"
    rm -rf "$WORK_DIR/libffi-3.4.6"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/libffi-3.4.6"
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --disable-shared --enable-static --disable-docs CC="$CC"
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
        rm -f "$SYSROOT"/usr/lib/*.la
    )
fi

# 4. glib-2.56.4 (last autotools GLib, internal pcre -> matches libglib-2.0.so.0 ABI)
if [[ ! -f "$SYSROOT/usr/lib/pkgconfig/glib-2.0.pc" ]]; then
    tb="$(fetch https://download.gnome.org/sources/glib/2.56/glib-2.56.4.tar.xz \
        27f703d125efb07f8a743666b580df0b4095c59fc8750e8890132c91d437504c)"
    rm -rf "$WORK_DIR/glib-2.56.4"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/glib-2.56.4"
        python3 - gio/gdbus-2.0/codegen/utils.py <<'PY'
from pathlib import Path
import sys

path = Path(sys.argv[1])
source = path.read_text()
source = source.replace("import distutils.version\n", "")
source = source.replace(
    "return (distutils.version.LooseVersion(v), key[1])",
    "return (tuple(int(part) for part in v.split('.')), key[1])",
)
if "distutils.version" in source:
    raise SystemExit("GLib code generator still depends on removed distutils")
path.write_text(source)
PY
        cat > config.cache << 'EOF'
glib_cv_stack_grows=no
glib_cv_uscore=no
ac_cv_func_posix_getpwuid_r=yes
ac_cv_func_posix_getgrgid_r=yes
EOF
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --cache-file=config.cache \
            --with-pcre=internal --disable-selinux --disable-fam --disable-xattr \
            --disable-libmount --disable-man --disable-gtk-doc-html CC="$CC"
        make -j"$JOBS"
        make -C glib DESTDIR="$SYSROOT" install
        make -C gobject DESTDIR="$SYSROOT" install
        make DESTDIR="$SYSROOT" install-pkgconfigDATA
        rm -f "$SYSROOT"/usr/lib/*.la
    )
fi

# 5. minimal dbus-1.14.10 (system bus only, no tests/docs/systemd/X11)
if [[ ! -f "$SYSROOT/usr/bin/dbus-daemon" ]]; then
    tb="$(fetch https://dbus.freedesktop.org/releases/dbus/dbus-1.14.10.tar.xz \
        ba1f21d2bd9d339da2d4aa8780c09df32fea87998b73da24f49ab9df1e36a50f)"
    rm -rf "$WORK_DIR/dbus-1.14.10"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/dbus-1.14.10"
        rm -f "$SYSROOT"/usr/lib/*.la
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --sysconfdir=/etc \
            --localstatedir=/var --runstatedir=/var/run \
            --disable-tests --disable-installed-tests --disable-modular-tests \
            --disable-systemd --disable-selinux --disable-libaudit --disable-apparmor \
            --disable-xml-docs --disable-doxygen-docs --disable-ducktype-docs \
            --without-x CC="$CC" EXPAT_CFLAGS="-I$SYSROOT/usr/include" EXPAT_LIBS="-L$SYSROOT/usr/lib -lexpat"
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
        rm -f "$SYSROOT"/usr/lib/*.la
    )
fi

# 6. readline-8.2 (for bluetoothctl)
if [[ ! -f "$SYSROOT/usr/lib/libreadline.a" ]]; then
    tb="$(fetch https://ftp.gnu.org/gnu/readline/readline-8.2.tar.gz \
        3feb7171f16a84ee82ca18a36d7b9be109a52c04f492a053331d7d1095007c35)"
    rm -rf "$WORK_DIR/readline-8.2"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/readline-8.2"
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --disable-shared --enable-static \
            bash_cv_wcwidth_broken=no CC="$CC"
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
    )
fi

# 7. minimal bluez-5.79 (core + network PAN/BNEP + serial SPP + bluetoothctl)
if [[ ! -f "$SYSROOT/usr/libexec/bluetooth/bluetoothd" ]]; then
    tb="$(fetch https://www.kernel.org/pub/linux/bluetooth/bluez-5.79.tar.xz \
        4164a5303a9f71c70f48c03ff60be34231b568d93a9ad5e79928d34e6aa0ea8a)"
    rm -rf "$WORK_DIR/bluez-5.79"
    tar -C "$WORK_DIR" -xf "$tb"
    (
        cd "$WORK_DIR/bluez-5.79"
        ln -sf "$OVERLAY_DIR/usr/lib/libtinfo.so.6" "$SYSROOT/usr/lib/libtinfo.so"
        ./configure --host="$HOST_TRIPLET" --prefix=/usr --sysconfdir=/etc --localstatedir=/var \
            --disable-udev --disable-systemd --disable-cups --disable-obex \
            --disable-a2dp --disable-avrcp --disable-bap --disable-bass \
            --disable-mcp --disable-ccp --disable-vcp --disable-micp \
            --disable-csip --disable-asha --disable-hid --disable-hog \
            --disable-health --disable-midi --disable-mesh --disable-manpages \
            --disable-datafiles --disable-tools --disable-monitor \
            --enable-network --enable-client \
            CC="$CC" LIBS="-Wl,--no-as-needed $OVERLAY_DIR/usr/lib/libtinfo.so.6"
        make -j"$JOBS"
        make DESTDIR="$SYSROOT" install
    )
fi

echo "[bt-build] installing minimal D-Bus & BlueZ binaries into rootfs_overlay..."
cp -a "$SYSROOT"/usr/lib/libexpat.so* "$OVERLAY_DIR/usr/lib/"
"$STRIP" --strip-unneeded "$OVERLAY_DIR"/usr/lib/libexpat.so.* 2>/dev/null || true
install -D -m 0755 "$SYSROOT/usr/bin/dbus-daemon" "$OVERLAY_DIR/usr/bin/dbus-daemon"
install -D -m 0755 "$SYSROOT/usr/bin/dbus-uuidgen" "$OVERLAY_DIR/usr/bin/dbus-uuidgen"
install -D -m 0755 "$SYSROOT/usr/bin/dbus-send" "$OVERLAY_DIR/usr/bin/dbus-send"
install -D -m 0755 "$SYSROOT/usr/libexec/bluetooth/bluetoothd" "$OVERLAY_DIR/usr/libexec/bluetooth/bluetoothd"
mkdir -p "$OVERLAY_DIR/usr/sbin"
ln -sf ../libexec/bluetooth/bluetoothd "$OVERLAY_DIR/usr/sbin/bluetoothd"
install -D -m 0755 "$SYSROOT/usr/bin/bluetoothctl" "$OVERLAY_DIR/usr/bin/bluetoothctl"
if [[ -f "$WORK_DIR/bluez-5.79/tools/btmgmt" ]]; then
    install -D -m 0755 "$WORK_DIR/bluez-5.79/tools/btmgmt" "$OVERLAY_DIR/usr/bin/btmgmt"
fi

"$STRIP" --strip-unneeded \
    "$OVERLAY_DIR/usr/bin/dbus-daemon" \
    "$OVERLAY_DIR/usr/bin/dbus-uuidgen" \
    "$OVERLAY_DIR/usr/bin/dbus-send" \
    "$OVERLAY_DIR/usr/libexec/bluetooth/bluetoothd" \
    "$OVERLAY_DIR/usr/bin/bluetoothctl" \
    "$OVERLAY_DIR/usr/bin/btmgmt" 2>/dev/null || true

# Minimal D-Bus system config + BlueZ D-Bus policy + main.conf
mkdir -p "$OVERLAY_DIR/etc/dbus-1/system.d" "$OVERLAY_DIR/etc/bluetooth"
install -D -m 0644 "$SYSROOT/usr/share/dbus-1/system.conf" "$OVERLAY_DIR/etc/dbus-1/system.conf" 2>/dev/null || \
    install -D -m 0644 "$SYSROOT/etc/dbus-1/system.conf" "$OVERLAY_DIR/etc/dbus-1/system.conf"
# The /usr/share config includes the legacy /etc one. Installed as /etc/dbus-1/system.conf
# it would include itself and dbus-daemon would exit with "Circular inclusion".
sed -i '\#<include[^>]*>/etc/dbus-1/system\.conf</include>#d' "$OVERLAY_DIR/etc/dbus-1/system.conf"

if [[ -f "$WORK_DIR/bluez-5.79/src/bluetooth.conf" ]]; then
    install -D -m 0644 "$WORK_DIR/bluez-5.79/src/bluetooth.conf" "$OVERLAY_DIR/etc/dbus-1/system.d/bluetooth.conf"
fi

cat > "$OVERLAY_DIR/etc/dbus-1/system-local.conf" << 'EOF'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <limit name="max_incoming_bytes">1048576</limit>
  <limit name="max_outgoing_bytes">1048576</limit>
  <limit name="max_message_size">131072</limit>
</busconfig>
EOF

cat > "$OVERLAY_DIR/etc/bluetooth/main.conf" << 'EOF'
[General]
Name = EV3-Bricked
Class = 0x020104
DiscoverableTimeout = 0
PairableTimeout = 0
AlwaysPairable = true
JustWorksRepairing = always

[Policy]
AutoEnable = true
EOF

echo "[bt-build] minimal D-Bus + BlueZ ready!"
