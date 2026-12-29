#!/usr/bin/env python3
"""Merge minimal BusyBox fragment onto a full allnoconfig base."""
import pathlib

base = pathlib.Path("/br/out/build/busybox-1.36.1/.config")
frag = pathlib.Path("/work/br2-external/board/polyglot/busybox.config")
out = pathlib.Path("/br/out/polyglot-busybox.config")

vals = {}
for line in base.read_text().splitlines():
    if line.startswith("# CONFIG_") and line.endswith(" is not set"):
        vals[line[2:-11]] = "n"
    elif line.startswith("CONFIG_") and "=" in line:
        k, v = line.split("=", 1)
        vals[k] = v

for line in frag.read_text().splitlines():
    line = line.strip()
    if not line or line.startswith("#"):
        continue
    if "=" in line:
        k, v = line.split("=", 1)
        vals[k] = v

lines = [f"# {k} is not set" if vals[k] == "n" else f"{k}={vals[k]}" for k in sorted(vals)]
out.write_text("\n".join(lines) + "\n")
print(f"merge_busybox: wrote {len(lines)} symbols to {out}")
