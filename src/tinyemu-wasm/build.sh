#!/bin/sh
set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/dist/build"
TEMU="$ROOT/vendor/TinyEMU"
SRC="$ROOT/src/tinyemu-wasm"
mkdir -p "$OUT"

echo "==> Building unlzma.wasm and tinyemu.{js,wasm} via emscripten/emsdk..."

docker run --rm \
  -v "$ROOT:/work" \
  -w /work \
  emscripten/emsdk:latest \
  sh -eu -c '
    echo "--> Compiling unlzma.wasm (standalone)"
    emcc -O3 -Wall -Wextra -fno-exceptions \
      -s STANDALONE_WASM=1 \
      -s ERROR_ON_UNDEFINED_SYMBOLS=1 \
      -s INITIAL_MEMORY=67108864 \
      -s ALLOW_MEMORY_GROWTH=1 \
      -s EXPORTED_FUNCTIONS="[\"_unlzma_get_size\",\"_unlzma_decode\",\"_unlzma_get_heap_base\"]" \
      --no-entry \
      -o dist/build/unlzma.wasm \
      src/tinyemu-wasm/unlzma.c

    echo "--> Compiling TinyEMU (riscv32, stripped: no x86/SLIRP/PCI/HTTP)"
    OBJDIR=dist/build/temu-obj
    mkdir -p "$OBJDIR"
    EMCFLAGS="-O2 -Wall -DEMSCRIPTEN -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -fno-strict-aliasing -Ivendor/TinyEMU"

    for f in softfp virtio simplefb iomem cutils elf riscv_machine; do
      emcc $EMCFLAGS -c "vendor/TinyEMU/${f}.c" -o "$OBJDIR/${f}.o"
    done
    emcc $EMCFLAGS -DMAX_XLEN=32 -DCONFIG_RISCV_MAX_XLEN=32 -c vendor/TinyEMU/riscv_cpu.c -o "$OBJDIR/riscv_cpu32.o"
    emcc $EMCFLAGS -c src/tinyemu-wasm/machine_polyglot.c -o "$OBJDIR/machine_polyglot.o"
    emcc $EMCFLAGS -c src/tinyemu-wasm/jsemu_polyglot.c -o "$OBJDIR/jsemu_polyglot.o"

    emcc -O3 \
      -s WASM=1 \
      -s NO_EXIT_RUNTIME=1 \
      -s FILESYSTEM=0 \
      -s INITIAL_MEMORY=83886080 \
      -s ALLOW_MEMORY_GROWTH=1 \
      -s EXPORTED_FUNCTIONS="[\"_malloc\",\"_free\",\"_console_queue_char\",\"_display_key_event\",\"_vm_start_mem\"]" \
      -s EXPORTED_RUNTIME_METHODS="[\"ccall\",\"cwrap\",\"stringToUTF8\",\"lengthBytesUTF8\",\"HEAPU8\",\"HEAPU32\"]" \
      --js-library src/tinyemu-wasm/lib_polyglot.js \
      -o dist/build/tinyemu.js \
      "$OBJDIR"/*.o
  '

ls -lh "$OUT/unlzma.wasm" "$OUT/tinyemu.wasm" "$OUT/tinyemu.js"
