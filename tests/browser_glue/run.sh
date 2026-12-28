#!/bin/bash
# Browser (emscripten) coprocessor glue regression, built natively with gcc:
# browser_uart.inc + browser_endpoint.c + vendored firmware, EM_JS stubbed
# (stub/emscripten.h). Runs plain and under ASan/UBSan. No emscripten needed.
set -e
H=$(cd "$(dirname "$0")" && pwd)
T=$(cd "$H/../.." && pwd)
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
cd "$T"
FW=""
for x in wire session endpoint services game client direct relay pace oob voice_core; do FW="$FW browser_firmware/src/un_$x.c"; done
SRC="$H/browser_glue_harness.c browser_endpoint.c $FW browser_firmware/src/uzenet_coproc.c browser_firmware/src/uzenet_coproc_cpu.c"
F="-std=gnu17 -DTARGET_EMSCRIPTEN -D__EMSCRIPTEN__ -DVER_DATE=0x20260805 -DFLAG_AVR_GPIO=0 -DENABLE_MICROUI=1 -g -Wall -I$H/stub -I$T -I$T/browser_firmware/include"
gcc $F -O1 $SRC -o "$O/harness" -lm
gcc $F -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined $SRC -o "$O/harness_asan" -lm
"$O/harness" > "$O/plain.log" 2>&1 || { cat "$O/plain.log"; echo "browser glue: FAIL (plain)"; exit 1; }
ASAN_OPTIONS=detect_leaks=1 "$O/harness_asan" > "$O/asan.log" 2>&1 || { cat "$O/asan.log"; echo "browser glue: FAIL (asan/ubsan)"; exit 1; }
echo "browser glue: $(grep -c '^ok' "$O/plain.log") checks PASS (plain and ASan/UBSan)"
