#!/usr/bin/env bash
# Builds the files of a release in an empty Debian, as root. GitHub runs it in a container, see
# .github/workflows/release.yml. The compiler has to be from Debian forky: its glibc goes to the brick,
# and the programs in rootfs_overlay need this version.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -q -y --no-install-recommends \
    ca-certificates curl git python3 xz-utils bzip2 zip unzip cpio file procps \
    gcc g++ make cmake bc bison flex perl kmod libssl-dev libelf-dev pkg-config gettext \
    gcc-arm-linux-gnueabi g++-arm-linux-gnueabi \
    u-boot-tools parted dosfstools e2fsprogs kpartx mount lzop lz4 qemu-user openjdk-21-jdk-headless

# the plugin is compiled with the oldest IDEA that it supports
idea=/opt/idea-2025.3
if [[ ! -d $idea/lib ]]; then
    curl -fsSL --retry 3 -o /tmp/idea.tar.gz https://github.com/JetBrains/intellij-community/releases/download/idea/2025.3.6.4/idea-2025.3.6.4.tar.gz
    echo "2f24c082de3336a6ad59be78e489524ccc9e1c19698aa14f96d746d4de861a2e  /tmp/idea.tar.gz" | sha256sum -c
    mkdir -p $idea
    tar -xzf /tmp/idea.tar.gz -C $idea --strip-components=1 --wildcards '*/lib/*'
    rm /tmp/idea.tar.gz
fi

# the version of the kernel has the commit in it
git config --global --add safe.directory '*'
# The firmware of PRU1 is ready. D-Bus and BlueZ have to rebuild their sysroot even
# though the final Bluetooth programs are already in rootfs_overlay.
mkdir -p build/.stamps
touch build/.stamps/firmware.stamp
bash scripts/build_bt_minimal.sh
touch build/.stamps/bt_minimal.stamp
EV3_IDEA=$idea SKIP_ANDROID=1 ./build.sh release
