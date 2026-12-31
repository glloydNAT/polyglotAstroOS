---
name: polyglot-packager
description: >-
  Builds and verifies self-contained PNG + HTML + ZIP polyglot artifacts using
  the post-IHDR tEXt comment-framing layout with shifted trailing ZIP offsets,
  injected EXPECTED_HASHES SHA-256 digests, and SHA256SUMS verification. Use
  this skill when the user asks to package, audit, or port a web app, Wasm VM,
  or offline bundle into a PNG/HTML/ZIP polyglot file.
---

# Polyglot Packager (PNG + HTML + ZIP)

Packages a self-contained HTML/JS/CSS loader and its binary payload assets into
a single valid PNG file that also parses as HTML in a browser and extracts
cleanly with `unzip` / `7z`.

## Required Binary Layout

1. **Verbatim PNG prefix head**: 8-byte PNG signature (`\x89PNG\r\n\x1a\n`) +
   `IHDR` chunk verbatim from the cover PNG (never re-encode the cover image).
2. **Post-`IHDR` `tEXt` chunk**: Immediately after `IHDR` (offset 33 for a
   standard 13-byte `IHDR`), insert a single `tEXt` chunk with exact UTF-8
   framing:
   ```text
   polyglot\0-->\n<self-contained HTML/CSS/JS loader>\n<!--
   ```
   - The `-->` closes any implicit HTML comment context over the preceding PNG
     bytes; `\n<!--` opens a comment that hides the trailing PNG chunks and ZIP
     archive from the HTML parser.
   - Compute CRC-32 over `b"tEXt" + payload` and write length/CRC big-endian.
3. **Verbatim PNG prefix tail**: Remaining original PNG chunks through `IEND`.
4. **Shifted trailing ZIP archive**: Append immediately after `IEND`.
   - Use `ZIP_STORED` (method `0`) for already-compressed payloads (e.g.,
     `.lzma`, `.gz`) and `ZIP_DEFLATED` (method `8`) for compressible assets
     (`.wasm`, `.js`, `.mjs`, `.css`, `.html`, `.mid`).
   - Build the ZIP starting at offset `0`, then shift every Central Directory
     header's Local File Header offset (offset `+42`) and the EOCD Central
     Directory offset (offset `+16`) by the exact byte length of the PNG +
     `tEXt` prefix (`len(png_prefix)`).
   - Deduplicate byte-identical copies across asset directories when packing.

## Self-Contained HTML & Integrity Manifest

1. **Inline entry assets**: Inline the entry stylesheet (`<style>...</style>`)
   and entry module script (`<script type="module">...</script>`) into the
   HTML written into the `tEXt` chunk so it does not require external `/assets/`
   requests for initial render. Escape any `</script` inside inlined JS as
   `<\/script`.
2. **Compute full 64-hex-char SHA-256 digests** for every trailing ZIP payload
   file (excluding the HTML loader itself to avoid circular hashing).
3. **Inject `EXPECTED_HASHES`** into the `<head>` of the loader HTML as JSON:
   ```html
   <script>const EXPECTED_HASHES = { ... };</script>
   ```
   If the target app is a self-booting loader (e.g., TinyEMU/Wasm), verify each
   extracted ZIP entry's SHA-256 against `EXPECTED_HASHES` before instantiating
   Wasm or booting.
4. **Write `SHA256SUMS`** alongside the output `.png` containing:
   ```text
   <64-hex-sha256>  <filename>.png
   ```
5. **Log a size breakdown** showing verbatim cover PNG size, `tEXt` chunk size,
   each ZIP entry's size/compression/SHA-256 prefix, container/compression
   delta, total byte/MiB size, and final `SHA256SUMS` digest.

## Verification Steps

Run all three checks after every polyglot build:

1. **Structure & framing check**:
   ```bash
   node .agents/skills/polyglot-packager/scripts/verify_polyglot.mjs <path/to/output.png>
   ```
2. **ZIP integrity check**:
   ```bash
   unzip -t <path/to/output.png>
   ```
   Confirm every entry reports `OK` with zero errors.
3. **Checksum manifest check** (from the output directory):
   ```bash
   shasum -a 256 -c SHA256SUMS
   ```

## Known Caveats

- Re-uploading or re-encoding the PNG strips the `tEXt` chunk and trailing ZIP.
- macOS Archive Utility rejects ZIPs whose `PK` header is not at byte `0`; use
  `unzip` or `7z`.
- Servers sending `X-Content-Type-Options: nosniff` with `image/png` will not
  execute the embedded HTML.
- On `file://` opaque origins, OPFS, multi-CPU `SharedArrayBuffer`, and
  OAuth 2.0 PKCE are disabled; auto-fetch of `location.href` may also be blocked,
  requiring a file-picker/drag-and-drop fallback to read the trailing ZIP.

## Reference Implementations

- Python: `/Users/grl/DEV/archive/proj/active/_meta/polygotOS/scripts/pack_polyglot.py`
- Node.js: `/Users/grl/DEV/archive/proj/active/rust/kestrel/web/scripts/build-polyglot.mjs`
