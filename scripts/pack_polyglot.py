#!/usr/bin/env python3
"""
Packer for PNG + HTML + ZIP polyglot Astrological Clock OS.

Layout:
  1. 8-byte PNG signature + IHDR chunk (verbatim from assets/cover.png)
  2. tEXt chunk: b"polyglot\x00-->\n" + <HTML/JS loader> + b"\n<!--"
  3. Remaining original PNG chunks (IDAT ... IEND)
  4. Trailing ZIP archive with CD (PK\x01\x02) and EOCD (PK\x05\x06) offsets
     shifted by exact byte length of the PNG + tEXt prefix.

Also computes full 64-hex-char SHA-256 checksums for every critical payload,
injects EXPECTED_HASHES into the loader HTML, and writes dist/SHA256SUMS.
"""
import hashlib
import io
import json
import os
import struct
import sys
import zipfile
import zlib
from pathlib import Path

PNG_SIG = b"\x89PNG\r\n\x1a\n"


def png_chunk(ctype: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(ctype + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + ctype + data + struct.pack(">I", crc)


def patch_lzma_size(lzma_path: Path, raw_path: Path) -> bytes:
    """Ensure bytes 5..12 of .lzma alone header contain the exact LE uncompressed size."""
    raw_len = raw_path.stat().st_size
    data = bytearray(lzma_path.read_bytes())
    if len(data) < 13:
        raise ValueError(f"{lzma_path} is too short to be a valid .lzma file")
    data[5:13] = struct.pack("<Q", raw_len)
    return bytes(data)


def shift_zip_offsets(zip_bytes: bytes, shift: int) -> bytes:
    """Shift ZIP Central Directory local-header offsets and EOCD CD offset by `shift`."""
    buf = bytearray(zip_bytes)
    eocd_off = buf.rfind(b"PK\x05\x06")
    if eocd_off < 0:
        raise ValueError("EOCD (PK\\x05\\x06) not found in ZIP")
    total_entries = struct.unpack_from("<H", buf, eocd_off + 10)[0]
    cd_offset = struct.unpack_from("<I", buf, eocd_off + 16)[0]

    p = cd_offset
    for _ in range(total_entries):
        if buf[p:p + 4] != b"PK\x01\x02":
            raise ValueError(f"Expected CD header at {p}, got {bytes(buf[p:p+4])!r}")
        lfh_off = struct.unpack_from("<I", buf, p + 42)[0]
        struct.pack_into("<I", buf, p + 42, lfh_off + shift)
        name_len, extra_len, comment_len = struct.unpack_from("<HHH", buf, p + 28)
        p += 46 + name_len + extra_len + comment_len

    struct.pack_into("<I", buf, eocd_off + 16, cd_offset + shift)
    return bytes(buf)


def build_emscripten_wrapper(tinyemu_js_path: Path) -> str:
    """Wrap Emscripten's generated tinyemu.js inside a createTinyEMU(ModuleOpts) factory."""
    raw = tinyemu_js_path.read_text(encoding="utf-8")
    # Emscripten default output declares global `var Module = ...` without MODULARIZE.
    # Wrapping it cleanly lets our Boot handler pass `wasmBinary` and resolve a Promise onReady.
    return (
        "function createTinyEMU(opts) {\n"
        "  return new Promise(function(resolve, reject) {\n"
        "    var Module = Object.assign({}, opts, {\n"
        "      onRuntimeInitialized: function() { resolve(Module); },\n"
        "      onAbort: function(what) { reject(new Error('TinyEMU abort: ' + what)); }\n"
        "    });\n"
        + raw
        + "\n  });\n}\n"
    )


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    build_dir = root / "dist" / "build"
    out_png = root / "dist" / "astro-clock-os.png"
    out_sums = root / "dist" / "SHA256SUMS"

    cover_path = root / "assets" / "cover.png"
    midi_path = root / "assets" / "age_of_aquarius.mid"
    tinysynth_path = root / "vendor" / "webaudio-tinysynth" / "webaudio-tinysynth.min.js"
    loader_path = root / "src" / "web" / "loader.html"
    tinyemu_js_path = build_dir / "tinyemu.js"

    # Collect payloads (name, bytes, zip_compression)
    payloads = [
        ("fw_jump.bin.lzma", patch_lzma_size(build_dir / "fw_jump.bin.lzma", build_dir / "fw_jump.bin"), zipfile.ZIP_STORED),
        ("Image.lzma", patch_lzma_size(build_dir / "Image.lzma", build_dir / "Image"), zipfile.ZIP_STORED),
        ("rootfs.cpio.lzma", patch_lzma_size(build_dir / "rootfs.cpio.lzma", build_dir / "rootfs.cpio"), zipfile.ZIP_STORED),
        ("tinyemu.wasm", (build_dir / "tinyemu.wasm").read_bytes(), zipfile.ZIP_DEFLATED),
        ("unlzma.wasm", (build_dir / "unlzma.wasm").read_bytes(), zipfile.ZIP_DEFLATED),
        ("age_of_aquarius.mid", midi_path.read_bytes(), zipfile.ZIP_DEFLATED),
    ]

    # Full 64-hex-char SHA-256 digests of every critical payload component
    expected_hashes = {
        name: hashlib.sha256(data).hexdigest()
        for name, data, _ in payloads
    }

    # Build HTML/JS loader with inlined scripts + EXPECTED_HASHES
    html = loader_path.read_text(encoding="utf-8")
    tinysynth_js = tinysynth_path.read_text(encoding="utf-8")
    tinyemu_js = build_emscripten_wrapper(tinyemu_js_path)
    html = html.replace("/*__TINYSYNTH_JS__*/", tinysynth_js)
    html = html.replace("/*__TINYEMU_JS__*/", tinyemu_js)
    html = html.replace("/*__EXPECTED_HASHES_JSON__*/ {}", json.dumps(expected_hashes, indent=2))
    html_bytes = html.encode("utf-8")

    # Parse original cover.png verbatim without re-encoding
    cover = cover_path.read_bytes()
    if cover[:8] != PNG_SIG:
        raise ValueError("cover.png is not a valid PNG")
    ihdr_len = struct.unpack(">I", cover[8:12])[0]
    if cover[12:16] != b"IHDR":
        raise ValueError("cover.png missing IHDR chunk at offset 8")
    ihdr_end = 8 + 12 + ihdr_len
    prefix_head = cover[:ihdr_end]
    prefix_tail = cover[ihdr_end:]

    # Inject HTML/JS inside a PNG tEXt chunk immediately after IHDR
    text_payload = b"polyglot\x00-->\n" + html_bytes + b"\n<!--"
    text_chunk = png_chunk(b"tEXt", text_payload)
    png_prefix = prefix_head + text_chunk + prefix_tail

    # Build ZIP archive in memory
    zbuf = io.BytesIO()
    with zipfile.ZipFile(zbuf, mode="w", allowZip64=False) as zf:
        for name, data, comp in payloads:
            zi = zipfile.ZipInfo(name)
            zi.compress_type = comp
            zf.writestr(zi, data)
    raw_zip = zbuf.getvalue()
    shifted_zip = shift_zip_offsets(raw_zip, len(png_prefix))

    final_bytes = png_prefix + shifted_zip
    out_png.parent.mkdir(parents=True, exist_ok=True)
    out_png.write_bytes(final_bytes)

    final_sha256 = hashlib.sha256(final_bytes).hexdigest()
    out_sums.write_text(f"{final_sha256}  {out_png.name}\n", encoding="utf-8")

    # Size breakdown
    print("=== Polyglot Size Breakdown ===")
    print(f"  cover.png (verbatim)   : {len(cover):>9,} bytes")
    print(f"  HTML/JS tEXt chunk     : {len(text_chunk):>9,} bytes")
    for name, data, comp in payloads:
        mode = "STORED" if comp == zipfile.ZIP_STORED else "DEFLATED"
        print(f"  ZIP/{name:<20}: {len(data):>9,} bytes ({mode})  sha256={expected_hashes[name][:16]}...")
    print(f"  ZIP container overhead : {len(raw_zip) - sum(len(d) for _, d, _ in payloads):>9,} bytes")
    print(f"  TOTAL polyglot PNG     : {len(final_bytes):>9,} bytes ({len(final_bytes)/(1024*1024):.2f} MiB)")
    print(f"  SHA256SUMS             : {final_sha256}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
