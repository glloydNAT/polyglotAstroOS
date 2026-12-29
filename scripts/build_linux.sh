#!/bin/sh
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/dist/build"
mkdir -p "$OUT"

echo "==> Building RISC-V 32-bit musl Linux + OpenSBI + initramfs + astro-clock in Docker..."

docker volume create polyglot_br2_dl >/dev/null
docker volume create polyglot_br2_build >/dev/null

docker run --rm \
  -v "$ROOT:/work:ro" \
  -v "$OUT:/out" \
  -v polyglot_br2_dl:/dl \
  -v polyglot_br2_build:/br \
  mcr.microsoft.com/devcontainers/cpp:1-debian-12 \
  bash -eu -c '
    export DEBIAN_FRONTEND=noninteractive
    if ! command -v bc >/dev/null 2>&1 || ! command -v lzma >/dev/null 2>&1; then
      apt-get update -qq
      apt-get install -y -qq build-essential bc bison flex cpio unzip rsync file \
        python3 libncurses-dev libssl-dev libelf-dev git wget curl xz-utils lzma p7zip-full
    fi

    # Download Buildroot 2024.11.1 if not already cached
    BR_VER=2024.11.1
    BR_DIR=/br/buildroot-${BR_VER}
    if [ ! -d "$BR_DIR" ]; then
      echo "--> Downloading Buildroot ${BR_VER}..."
      mkdir -p /br
      curl -fsSL "https://buildroot.org/downloads/buildroot-${BR_VER}.tar.xz" | tar -xJ -C /br
    fi

    mkdir -p /br/out
    cd "$BR_DIR"

    # Buildroot refuses root without FORCE_UNSAFE_CONFIGURE=1
    export FORCE_UNSAFE_CONFIGURE=1
    export BR2_DL_DIR=/dl

    echo "--> Configuring Buildroot with polyglot_riscv32_defconfig..."
    make O=/br/out BR2_EXTERNAL=/work/br2-external polyglot_riscv32_defconfig

    echo "--> Building minimal allnoconfig BusyBox config..."
    make -C /br/out/build/busybox-1.36.1 allnoconfig >/dev/null
    python3 /work/scripts/merge_busybox.py
    # Force Buildroot to use our clean allnoconfig-derived BusyBox config
    sed -i "s|^BR2_PACKAGE_BUSYBOX_CONFIG=.*|BR2_PACKAGE_BUSYBOX_CONFIG=\"/br/out/polyglot-busybox.config\"|" /br/out/.config
    rm -f /br/out/build/busybox-1.36.1/.stamp_configured /br/out/build/busybox-1.36.1/.stamp_built
    make -C /br/out/build/busybox-1.36.1 clean >/dev/null 2>&1 || true

    echo "--> Building (toolchain cached, building kernel + OpenSBI + busybox + astro-clock)..."
    make O=/br/out -j"$(nproc)"

    echo "--> Copying images and LZMA-compressing for unlzma.wasm..."
    cat /br/out/images/fw_jump.bin > /out/fw_jump.bin
    cat /br/out/images/Image > /out/Image
    cat /br/out/images/rootfs.cpio > /out/rootfs.cpio

    # Compress in .lzma (alone format, 13-byte header, lc=3 lp=0 pb=2) for unlzma.wasm
    xz --format=lzma -9 -c /out/fw_jump.bin > /out/fw_jump.bin.lzma
    xz --format=lzma -9 -c /out/Image > /out/Image.lzma
    xz --format=lzma -9 -c /out/rootfs.cpio > /out/rootfs.cpio.lzma

    echo "--> Checking astro-clock ELF dynamic dependencies:"
    /br/out/host/bin/riscv32-buildroot-linux-musl-readelf -d /br/out/target/usr/bin/astro-clock | grep NEEDED || true

    echo "--> Artifact sizes:"
    ls -lh /out/fw_jump.bin* /out/Image* /out/rootfs.cpio*
  '
