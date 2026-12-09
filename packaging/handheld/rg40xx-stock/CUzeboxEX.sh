#!/bin/sh
# CUzeboxEX for the Anbernic RG40XX on stock firmware. Started from PORTS.
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)" || exit 1
APP="$HERE/CUzeboxEX"
cd "$APP" 2>/dev/null || { echo "CUzeboxEX folder not found beside $0" > "$HERE/cuzebox-error.txt"; exit 1; }
[ -f log.txt ] && mv -f log.txt log-previous.txt
exec > "$APP/log.txt" 2>&1
[ -f config.cfg ] || cp config.default.cfg config.cfg
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp}"

# Saving API Server = on in the Tools menu selects the slower debugging program.
BIN=cuzebox
if grep -q '^ApiServer=1' config.cfg && [ -f cuzebox-api ]; then BIN=cuzebox-api; fi

# The card is often mounted without execute permission: run from /tmp.
RUN="/tmp/cuzebox-run.$$"
mkdir -p "$RUN" && cp "$BIN" "$RUN/cuzebox" && chmod 755 "$RUN/cuzebox"
[ -x "$RUN/cuzebox" ] || { RUN="$APP"; BIN="$APP/$BIN"; }
[ "$RUN" = "$APP" ] || BIN="$RUN/cuzebox"

# Built-in buttons, by position (SDL "a" is the bottom button). b6 is Select and
# b8 is M; PortMaster's own mapping has those two the other way round.
export SDL_GAMECONTROLLERCONFIG="19000000010000000100000000010000,ANBERNIC-keys,a:b1,b:b0,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,guide:b8,leftstick:b9,lefttrigger:b10,righttrigger:b11,rightstick:b12,dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,"

ROM=""
for f in "$1" "$APP"/*.uze "$APP"/*.UZE "$APP"/*.hex "$APP"/*.HEX; do
 [ -n "$f" ] && [ -f "$f" ] && { ROM="$f"; break; }
done
date; echo "program: $BIN"; echo "game: ${ROM:-none}"
if [ -n "$ROM" ]; then "$BIN" "$ROM" & else "$BIN" & fi
EMU=$!
trap 'kill -TERM "$EMU" 2>/dev/null' INT TERM HUP
wait "$EMU"; status=$?
while kill -0 "$EMU" 2>/dev/null; do wait "$EMU"; status=$?; done
echo "exit status $status"
[ "$RUN" = "$APP" ] || rm -rf "$RUN"
sync
exit 0
