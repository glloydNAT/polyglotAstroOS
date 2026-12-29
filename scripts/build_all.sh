#!/bin/sh
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/src/tinyemu-wasm/build.sh"
"$ROOT/scripts/build_linux.sh"
python3 "$ROOT/scripts/pack_polyglot.py"
