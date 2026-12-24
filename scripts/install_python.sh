#!/usr/bin/env bash
# Installs CPython, MicroPython and the bindings of libev3core into the rootfs given
# as the first argument. libev3core.so must already be in LIB_DIR.
#
# The binaries come from Debian 13 (trixie) "armel", the last Debian release for
# ARMv5TE without an FPU, which is exactly the CPU of the EV3. The checksums were
# taken from a package index with a valid signature of the Debian archive.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DL_DIR="${BUILD_DIR:-$ROOT_DIR/build}/dl"
STAGING="${1:?usage: $0 <rootfs>}"
PY=python3.13
CORE="$ROOT_DIR/system/libev3core"
LIB_DIR="${LIB_DIR:-$ROOT_DIR/build/lib}"
CC="${CROSS_COMPILE:-arm-linux-gnueabi-}gcc"
MIRRORS=(
    https://deb.debian.org/debian
    # keeps old versions after Debian has replaced them by an update
    https://snapshot.debian.org/archive/debian/20261219T000000Z
)

PACKAGES=(
    "c4e37bd9f536c63bf80152e6bd018e26cf4138bc222b04c7450af79ca8a45ad4 pool/main/p/python3.13/python3.13-minimal_3.13.5-2+deb13u5_armel.deb"
    "9e258577203687d98e641bba8b98675ba594598ab3b26042be4e2b1ffcf5669c pool/main/p/python3.13/libpython3.13-minimal_3.13.5-2+deb13u5_armel.deb"
    "9ad3c311789722dbdb7e94d8c41bf861bd969ce790a8d9da397a40dc93b244f7 pool/main/p/python3.13/libpython3.13-stdlib_3.13.5-2+deb13u5_armel.deb"
    "1283134deded1d1803e6c1165ae690ace0b0ec50f71b8d9b668e5075687464ae pool/main/o/openssl/libssl3t64_3.5.9-1~deb13u1_armel.deb"
    "1ec5199d5b4b6ac8ff18cdcd80f46fc1342b8e3367aff4ac4f078dcf22ccae0a pool/main/z/zlib/zlib1g_1.3.dfsg+really1.3.1-1+deb13u1_armel.deb"
    "30307c39366d0e21a166407a20069354549baf874cbb9b4ef1ec7023398f4398 pool/main/libz/libzstd/libzstd1_1.5.7+dfsg-1_armel.deb"
    "133a0a2dbaeff15a8264b15b13c557f23fcd67cdc85c001c9bfc04ecaef953b3 pool/main/g/gcc-14/libatomic1_14.2.0-19_armel.deb"
    "582d2c2592bb2c9f6e503f26c8c346a5518ce7f05d34ac0074645b89c5dea8e0 pool/main/s/sqlite3/libsqlite3-0_3.46.1-7+deb13u2_armel.deb"
    "5a8c91484148475b8e794bc8eef5cf26362829193b7f38ce9939ac156c8f6087 pool/main/b/bzip2/libbz2-1.0_1.0.8-6_armel.deb"
    "8af006a8caebfad47e898fde37e78d7ad4642f6cb572231a977ccbdc9a6396a0 pool/main/x/xz-utils/liblzma5_5.8.1-1+deb13u2_armel.deb"
    "2aa9657b33d560a71a6c8a6cf088bf6694e7899739b5aece527c1243ae1fa641 pool/main/u/util-linux/libuuid1_2.41.5-0+deb13u1_armel.deb"
    "6da268d687babc9ca1e3b5d41d8f34faa308931852361f94524cb0e3ef828def pool/main/n/ncurses/libncursesw6_6.5+20250216-2_armel.deb"
    "1cc089e09640a2f1c9e506b99e2337d46945e7b16627fbda2dac81e71ce349ef pool/main/m/micropython/micropython_1.25.0+ds-1_armel.deb"
    "f15c4f775f3dd51b0bc8c4e6049dace7966ecda0eee76338ca3b90621e8fa503 pool/main/m/mbedtls/libmbedcrypto16_3.6.6-0.1~deb13u1_armel.deb"
    "a0b94bca4594ebc6cf74f281a696e707ba6b9a14ff509636a4a7c96d7f77bf86 pool/main/m/mbedtls/libmbedtls21_3.6.6-0.1~deb13u1_armel.deb"
    "334490c92d9ae0bff44b0038fec13eb00620427df6a1be4844d67cc234d3cbe1 pool/main/m/mbedtls/libmbedx509-7_3.6.6-0.1~deb13u1_armel.deb"
)

# only for compiling the extension module
HEADERS="44a56433568027bbe9824cea2d48021a60b822d1841c91d4ffce4bdc0c67a982 pool/main/p/python3.13/libpython3.13-dev_3.13.5-2+deb13u5_armel.deb"

fetch() {
    local sha256="$1" path="$2" mirror
    local file="$DL_DIR/${path##*/}"
    if [[ ! -f "$file" ]]; then
        echo "[python] downloading ${path##*/}" >&2
        for mirror in "${MIRRORS[@]}"; do
            curl -fsSL --retry 3 -o "$file.part" "$mirror/$path" && break
        done
        mv "$file.part" "$file"
    fi
    if ! echo "$sha256  $file" | sha256sum -c --status; then
        echo "[python] ERROR: checksum mismatch: $file (delete it and retry)" >&2
        return 1
    fi
    echo "$file"
}

mkdir -p "$DL_DIR"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

for entry in "${PACKAGES[@]}"; do
    read -r sha256 path <<< "$entry"
    deb="$(fetch "$sha256" "$path")"
    dpkg-deb -x "$deb" "$work"
done

# No terminal on the brick needs these, and dbm would pull in Berkeley DB.
lib="$work/usr/lib/$PY"
rm -rf "$lib"/{pydoc_data,__phello__,_pyrepl} "$lib"/lib-dynload/{_dbm,_test,_xx,xx}*

install -d "$STAGING/usr/bin" "$STAGING/usr/lib/micropython"
rm -rf "${STAGING:?}/usr/lib/$PY"
cp -a "$lib" "$STAGING/usr/lib/"
install -m 0755 "$work/usr/bin/$PY" "$work/usr/bin/micropython" "$STAGING/usr/bin/"
ln -sfn "$PY" "$STAGING/usr/bin/python3"
ln -sfn python3 "$STAGING/usr/bin/python"

# Libraries that the system already has stay as they are.
for so in "$work"/usr/lib/arm-linux-gnueabi/*.so*; do
    name="${so##*/}"
    if [[ -L "$so" ]]; then
        [[ -e "$STAGING/lib/$name" || -e "$STAGING/usr/lib/$name" ]] && continue
        install -m 0644 "$(readlink -f "$so")" "$STAGING/usr/lib/$name"
    elif [[ "$name" =~ \.so\.[0-9]+$ ]]; then
        # the file name is the soname
        [[ -e "$STAGING/lib/$name" || -e "$STAGING/usr/lib/$name" ]] && continue
        install -m 0644 "$so" "$STAGING/usr/lib/$name"
    fi
done

# The functions of libev3core: a C extension for CPython, ffi for MicroPython.
read -r sha256 path <<< "$HEADERS"
deb="$(fetch "$sha256" "$path")"
mkdir "$work/dev" "$work/gen"
dpkg-deb -x "$deb" "$work/dev"
python3 "$CORE/bindings/generate.py" "$CORE/include/ev3/c_api.h" "$work/gen"
install -d "$STAGING/usr/lib/python3/dist-packages"
"$CC" -shared -fPIC -O2 -march=armv5te -mtune=arm926ej-s -Wall -Wextra -s \
    -I"$work/dev/usr/include/$PY" -I"$work/dev/usr/include" -I"$CORE/include" \
    -o "$STAGING/usr/lib/python3/dist-packages/_ev3.so" "$work/gen/ev3_python.c" -L"$LIB_DIR" -lev3core
install -m 0644 "$work/gen/_ev3.py" "$STAGING/usr/lib/micropython/_ev3.py"
install -m 0644 "$CORE/bindings/python/ev3core.py" "$STAGING/usr/lib/python3/dist-packages/ev3core.py"
ln -sfn ../python3/dist-packages/ev3core.py "$STAGING/usr/lib/micropython/ev3core.py"

# Compiling the modules on the brick takes a long time. Any CPython 3.13 writes the
# same bytecode, so the one for the brick is needed only when the host has another.
if command -v "$PY" >/dev/null; then
    host=("$PY")
elif command -v qemu-arm >/dev/null; then
    host=(qemu-arm -L "$STAGING" -E PYTHONHOME="$STAGING/usr" "$STAGING/usr/bin/$PY")
else
    host=()
    echo "[python] no $PY or qemu-arm, modules will be compiled on the brick" >&2
fi
if [[ ${#host[@]} -gt 0 ]]; then
    "${host[@]}" -I -m compileall -q -s "$STAGING" -p / \
        "$STAGING/usr/lib/$PY" "$STAGING/usr/lib/python3/dist-packages"
fi
echo "[python] installed $PY and micropython"
