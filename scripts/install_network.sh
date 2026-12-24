#!/usr/bin/env bash
# Installs the SSH/SFTP server and the firmware of USB Wi-Fi adapters into the
# rootfs given as the first argument. Run it after install_python.sh, which brings
# zlib and libcrypto. Everything comes from Debian 13 "armel"; the checksums were
# taken from a package index with a valid signature of the Debian archive.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DL_DIR="${BUILD_DIR:-$ROOT_DIR/build}/dl"
STAGING="${1:?usage: $0 <rootfs>}"
MIRRORS=(
    https://deb.debian.org/debian
    # keeps old versions after Debian has replaced them by an update
    https://snapshot.debian.org/archive/debian/20261219T000000Z
)

PACKAGES=(
    "5bcdb3e25f00dbe2dd336efb10bdac0b07eecbc3233318924d7469639f7e3197 pool/main/d/dropbear/dropbear-bin_2025.89-1~deb13u1_armel.deb"
    "0d9c2003739a7ff0a05e20eb87cb756898d3368a7c17938fbc5f14281fef8cb5 pool/main/o/openssh/openssh-sftp-server_10.0p1-7+deb13u4_armel.deb"
    "5dd0932d761731ed46e6e0dacfb0f19d9daa22785161f04eab23fa4948a13db9 pool/main/libt/libtomcrypt/libtomcrypt1_1.18.2+dfsg-7+b2_armel.deb"
    "6f3900387d1caaed1ebddadba0ee4497477b65fc3a362ab2d612a18538df09af pool/main/libt/libtommath/libtommath1_1.3.0-1_armel.deb"
    "f008e38227180b47442c7d4b2f79aaaeb5c56c66e4f55c6dd375c923c6b607cb pool/main/g/gmp/libgmp10_6.3.0+dfsg-3_armel.deb"
    "4c0ea6e7cfca77a186c91245b450cff5c004c12cfd68047742827843ec531b7b pool/main/libx/libxcrypt/libcrypt1_4.4.38-1_armel.deb"
    "925755a9b0891c7dc39bbb73d28ab8f7193d37303b5022e8bc9d458b9b4aaa4e pool/non-free-firmware/f/firmware-nonfree/firmware-realtek_20250410-2_all.deb"
    "957f82d72d413f4577f45bfad03237b1dd6f8693eddc226ac452f9c5d4187012 pool/non-free-firmware/f/firmware-nonfree/firmware-mediatek_20250410-2_all.deb"
    "f001b88b89b8a89f10ecc2fb8d941f59a86cfc690eeeb1f073d85b70d1b303c4 pool/main/o/open-ath9k-htc-firmware/firmware-ath9k-htc_1.4.0-110-ge888634+dfsg1-0.1_all.deb"
)

# Only the chips whose USB drivers are in the kernel config.
FIRMWARE=(
    rt2870.bin rt3070.bin mt7601u.bin
    ath9k_htc/htc_7010-1.4.0.fw ath9k_htc/htc_9271-1.4.0.fw
    rtlwifi/rtl8188eufw.bin rtlwifi/rtl8188fufw.bin
    rtlwifi/rtl8192cufw{,_A,_B,_TMSC}.bin
    rtlwifi/rtl8192eu_nic.bin rtlwifi/rtl8192fufw.bin
    rtlwifi/rtl8710bufw_{SMIC,UMC}.bin
    rtlwifi/rtl8723aufw_{A,B,B_NoBT}.bin rtlwifi/rtl8723bu_nic.bin
)

fetch() {
    local sha256="$1" path="$2" mirror
    local file="$DL_DIR/${path##*/}"
    if [[ ! -f "$file" ]]; then
        echo "[network] downloading ${path##*/}" >&2
        for mirror in "${MIRRORS[@]}"; do
            curl -fsSL --retry 3 -o "$file.part" "$mirror/$path" && break
        done
        mv "$file.part" "$file"
    fi
    if ! echo "$sha256  $file" | sha256sum -c --status; then
        echo "[network] ERROR: checksum mismatch: $file (delete it and retry)" >&2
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

install -D -m 0755 "$work/usr/sbin/dropbear" "$STAGING/usr/sbin/dropbear"
install -D -m 0755 "$work/usr/lib/openssh/sftp-server" "$STAGING/usr/lib/sftp-server"
for name in libtomcrypt.so.1 libtommath.so.1 libgmp.so.10 libcrypt.so.1; do
    [[ -e "$STAGING/lib/$name" || -e "$STAGING/usr/lib/$name" ]] && continue
    install -m 0644 "$(readlink -f "$work/usr/lib/arm-linux-gnueabi/$name")" "$STAGING/usr/lib/$name"
done

for name in "${FIRMWARE[@]}"; do
    # -L: some names are links to another file
    install -D -m 0644 "$(readlink -f "$work/usr/lib/firmware/$name")" "$STAGING/lib/firmware/$name"
done
echo "[network] installed the SSH server and the Wi-Fi firmware"
