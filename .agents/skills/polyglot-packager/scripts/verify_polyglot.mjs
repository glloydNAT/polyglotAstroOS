#!/usr/bin/env node
/**
 * Verifies a PNG + HTML + ZIP polyglot matches the post-IHDR tEXt layout:
 *   1. Valid PNG signature + IHDR at offset 8
 *   2. tEXt chunk immediately after IHDR framed with `polyglot\0-->\n` ... `\n<!--`
 *   3. EXPECTED_HASHES present in the tEXt HTML
 *   4. Remaining PNG chunks walk cleanly to IEND
 *   5. Trailing ZIP Local File Header (PK\x03\x04) starts immediately after IEND
 */
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";

const PNG_SIG = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const ZIP_LFH = Buffer.from([0x50, 0x4b, 0x03, 0x04]);

const target = process.argv[2];
if (!target) {
  console.error("Usage: node verify_polyglot.mjs <path/to/polyglot.png>");
  process.exit(2);
}

const fullPath = path.resolve(target);
const buf = fs.readFileSync(fullPath);
const errors = [];

if (buf.length < 33 || !buf.subarray(0, 8).equals(PNG_SIG)) {
  console.error("FAIL: Missing valid 8-byte PNG signature.");
  process.exit(1);
}

let offset = 8;
let chunkIndex = 0;
let sawTextAfterIhdr = false;
let iendEnd = -1;

while (offset + 8 <= buf.length) {
  const len = buf.readUInt32BE(offset);
  const type = buf.toString("ascii", offset + 4, offset + 8);
  const dataStart = offset + 8;
  const dataEnd = dataStart + len;
  const chunkEnd = dataEnd + 4;

  if (chunkEnd > buf.length) {
    errors.push(`Truncated PNG chunk ${type} at offset ${offset}`);
    break;
  }

  if (chunkIndex === 0 && type !== "IHDR") {
    errors.push(`Expected first PNG chunk to be IHDR, got ${type}`);
  }

  if (chunkIndex === 1) {
    if (type !== "tEXt") {
      errors.push(`Expected chunk immediately after IHDR to be tEXt, got ${type}`);
    } else {
      sawTextAfterIhdr = true;
      const data = buf.subarray(dataStart, dataEnd);
      const prefix = Buffer.from("polyglot\0-->\n", "utf8");
      const suffix = Buffer.from("\n<!--", "utf8");
      if (!data.subarray(0, prefix.length).equals(prefix)) {
        errors.push('tEXt chunk does not start with "polyglot\\0-->\\n"');
      }
      if (!data.subarray(data.length - suffix.length).equals(suffix)) {
        errors.push('tEXt chunk does not end with "\\n<!--"');
      }
      if (!data.includes(Buffer.from("EXPECTED_HASHES", "utf8"))) {
        errors.push("tEXt HTML is missing EXPECTED_HASHES manifest");
      }
    }
  }

  offset = chunkEnd;
  chunkIndex += 1;

  if (type === "IEND") {
    iendEnd = offset;
    break;
  }
}

if (!sawTextAfterIhdr) {
  errors.push("Did not find post-IHDR tEXt chunk.");
}

if (iendEnd < 0) {
  errors.push("Missing PNG IEND chunk.");
} else if (!buf.subarray(iendEnd, iendEnd + 4).equals(ZIP_LFH)) {
  errors.push(
    `Expected ZIP LFH (PK\\x03\\x04) immediately after IEND at offset ${iendEnd}, got ${buf.subarray(iendEnd, iendEnd + 4).toString("hex")}`,
  );
}

// Optional SHA256SUMS check in same directory.
const sumsPath = path.join(path.dirname(fullPath), "SHA256SUMS");
const actualSha = crypto.createHash("sha256").update(buf).digest("hex");
let sumsStatus = "not present";
if (fs.existsSync(sumsPath)) {
  const baseName = path.basename(fullPath);
  const lines = fs.readFileSync(sumsPath, "utf8").split(/\r?\n/);
  const match = lines.find((line) => line.trim().endsWith(` ${baseName}`));
  if (!match) {
    errors.push(`SHA256SUMS present but missing entry for ${baseName}`);
    sumsStatus = "missing entry";
  } else {
    const expectedSha = match.trim().split(/\s+/)[0];
    if (expectedSha !== actualSha) {
      errors.push(`SHA256SUMS mismatch: expected ${expectedSha}, got ${actualSha}`);
      sumsStatus = "mismatch";
    } else {
      sumsStatus = "OK";
    }
  }
}

if (errors.length > 0) {
  console.error(`FAIL: ${fullPath}`);
  for (const err of errors) console.error(`  - ${err}`);
  process.exit(1);
}

console.log(`OK: ${fullPath}`);
console.log(`  size       : ${buf.length.toLocaleString()} bytes`);
console.log(`  ZIP offset : ${iendEnd}`);
console.log(`  sha256     : ${actualSha}`);
console.log(`  SHA256SUMS : ${sumsStatus}`);
