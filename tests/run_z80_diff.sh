#!/bin/sh
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$ROOT/build/z80test}
mkdir -p "$OUT"
python3 -I "$ROOT/tools/akgen/gen_interp.py" "$OUT/z80_interp.cpp"
python3 -I "$ROOT/tests/gen_z80_rec_cases.py" "$OUT/z80_rec_cases.inc"
gcc -O1 -c "$ROOT/tests/sz_wrap.c" -o "$OUT/sz_wrap.o"
g++ -O1 -std=c++17 -Wall -I"$ROOT/src/z80" -I"$OUT" -c "$OUT/z80_interp.cpp" -o "$OUT/z80_interp.o"
g++ -O1 -std=c++17 -Wall -I"$ROOT/src/z80" -I"$OUT" "$ROOT/tests/z80_diff.cpp" "$OUT/z80_interp.o" "$OUT/sz_wrap.o" -o "$OUT/z80_diff"
"$OUT/z80_diff" "$@"
