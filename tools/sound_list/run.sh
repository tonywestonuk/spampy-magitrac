#!/bin/sh
# (Magitrac build) the FM-1's sounds as Program Change reaches them: bank = engine, program = the sound's place in
# that engine's run of the PRESETS list (ui.c bank_resolve / bank_key), both from 0.  Compiles the real BANK table
# (cut from ui.c) and engines.c on the Mac.  One line a sound: bank TAB prog TAB name TAB kind TAB engine TAB resolved.
# Magitrac's AI prompt (magitrac_server_s3/claude_ai.cpp, the FM1 list) is made from this: regenerate it when the
# sound list or the ordering changes.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${TMPDIR:-/tmp}/fm1_sound_list
mkdir -p "$OUT"
python3 - "$ROOT/firmware/src/ui.c" "$OUT/bank_src.h" <<'PY'
import sys
src = open(sys.argv[1]).read()
a = src.index('enum { BK_BASS'); b = src.index('#define NBANK', a)
open(sys.argv[2], 'w').write(src[a:src.index('\n', b) + 1])
PY
cc -std=gnu99 -w -fno-builtin -D_FORTIFY_SOURCE=0 -U_FORTIFY_SOURCE -D'section(x)=used' -I "$OUT" \
   -I "$ROOT/firmware/src" -I "$ROOT/build/gen" -I "$ROOT/firmware/hal" "$HERE/banklist.c" -o "$OUT/banklist"
"$OUT/banklist"
