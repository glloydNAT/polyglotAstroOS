# Polyglot Astrological Clock OS

![Polyglot Astrological Clock OS](dist/astro-clock-os.png)

[View `dist/astro-clock-os.html`](dist/astro-clock-os.html)

A single-file **PNG + HTML + ZIP polyglot** (~2.64 MiB) that:
- Displays as a valid 512×512 PNG cover image (`dist/astro-clock-os.png`).
- Opens as a self-contained web app when renamed/served as `.html` (`dist/astro-clock-os.html`).
- Extracts cleanly as a ZIP archive (`7z t` / `tar -tf`).
- Verifies full 64-hex SHA-256 checksums for every payload component at boot via Web Crypto (with a built-in pure-JS SHA-256 fallback when `crypto.subtle` is unavailable on `file://`) before instantiating WebAssembly or booting Linux.
- Decompresses OpenSBI, Linux, and the `initramfs` in the browser using a standalone `unlzma.wasm` decoder (~8.5 KB).
- Boots a minimal **RISC-V 32-bit `musl` Linux 6.6.63** system inside a stripped **TinyEMU** WebAssembly VM (64 MB guest RAM).
- Renders a live circular zodiac wheel (`Placidus` houses, 12 signs, 11 bodies, aspect lines, planetary table with retrograde flags, lunar phase bar, and next upcoming eclipse) directly to `/dev/fb0` (`simplefb` → `<canvas>`).
- Provides a simultaneous interactive **BusyBox `ash`** shell on `/dev/hvc0`.
- Plays `age_of_aquarius.mid` via `webaudio-tinysynth.min.js` on user click (creating/resuming `AudioContext` synchronously before any `await`).

---

## Project Layout

```
assets/                  Local cover.png and age_of_aquarius.mid
br2-external/            Buildroot external tree (riscv32 + musl + trimmed BusyBox + overlay)
scripts/
  build_linux.sh         Builds OpenSBI + Linux 6.6.63 + rootfs.cpio + astro-clock in Docker
  build_all.sh           Full pipeline: TinyEMU/unlzma Wasm -> Linux -> polyglot packer
  merge_busybox.py       Merges minimal BusyBox fragment onto allnoconfig
  pack_polyglot.py       Computes SHA-256 manifest, injects PNG tEXt loader, shifts ZIP offsets
src/
  astro-clock/           Direct /dev/fb0 C99 ephemeris renderer (ephemera + embedded 8×8 font)
  tinyemu-wasm/          Stripped TinyEMU frontend + standalone unlzma.c decoder
  web/loader.html        Single-page HTML/JS loader template
```

## Prerequisites

- **Docker** (running — used for Buildroot's case-sensitive Linux build and `emscripten/emsdk`)
- **Python 3** (for `scripts/pack_polyglot.py`)
- **Git**

## Upstream Dependencies

The build expects these upstream repositories in `./vendor/`:

```bash
mkdir -p vendor
git clone --depth 1 https://github.com/g200kg/webaudio-tinysynth.git vendor/webaudio-tinysynth
git clone --depth 1 https://github.com/fernandotcl/TinyEMU.git vendor/TinyEMU
git clone --depth 1 --filter=blob:none --no-checkout https://github.com/intellecat/ephemera.git vendor/ephemera
git -C vendor/ephemera sparse-checkout set --no-cone \
  /include/ /src/ /data/eph-1as.bin /data/eph-stars.bin \
  /data/asteroid_data.h /data/corr_data.h /data/delta_t_data.h /data/delta_t_data.cpp \
  /data/elp_data.h /data/pluto_data.h /data/stars_data.h /data/vsop87d_data.h \
  /Makefile /CMakeLists.txt /LICENSE /README.md
git -C vendor/ephemera checkout
```

Stage the ephemeris data file into the Buildroot overlay if not already present:

```bash
cp vendor/ephemera/data/eph-1as.bin br2-external/board/polyglot/rootfs-overlay/usr/share/ephemera/eph-1as.bin
```

## Building

```bash
./scripts/build_all.sh
```

Outputs:
- `dist/astro-clock-os.png` — final `PNG + HTML + ZIP` polyglot
- `dist/SHA256SUMS` — SHA-256 digest of the final polyglot

*(Do not re-encode `dist/astro-clock-os.png` after packing; doing so strips the `tEXt` chunk and trailing ZIP archive.)*

## Running Locally

### Option 1: Directly from `file://` (no server)

Open `dist/astro-clock-os.html` directly in your browser. Because browsers block `fetch(location.href)` on `file://` origins, a compact file-loader bar appears automatically:

1. Select or drag-and-drop `astro-clock-os.html` (or `astro-clock-os.png`) onto the page.
2. Optionally adjust latitude/longitude (or click **Use GPS**).
3. Click **Boot**.

All 6 SHA-256 checksums are still verified before Wasm instantiation (using `crypto.subtle` when available, or the built-in pure-JS SHA-256 fallback otherwise).

### Option 2: Over local HTTP (zero-prompt auto-fetch)

Copy the polyglot to `.html` without modifying its bytes and serve `dist/` over HTTP:

```bash
cp dist/astro-clock-os.png dist/astro-clock-os.html
python3 -m http.server 8765 --bind 127.0.0.1 --directory dist
```

Open <http://127.0.0.1:8765/astro-clock-os.html>, optionally adjust latitude/longitude (or click **Use GPS**), and click **Boot**. Click inside the **hvc0 Serial Console** panel and press `Enter` to open the BusyBox shell (`#`).

## Verifying

```bash
# Checksum
(cd dist && shasum -a 256 -c SHA256SUMS)

# PNG header
file dist/astro-clock-os.png

# Trailing ZIP
tar -tf dist/astro-clock-os.png
# or with p7zip:
7z t dist/astro-clock-os.png
```

## Licenses

This project's original code is licensed under the **MIT License** (see [LICENSE](LICENSE)).

Third-party components retain their own licenses:
- **TinyEMU** — MIT
- **Ephemera** — MIT
- **webaudio-tinysynth** — Apache-2.0
- **Linux / BusyBox / OpenSBI / musl / Buildroot** — GPL-2.0 / BSD-2-Clause / MIT (respectively)
