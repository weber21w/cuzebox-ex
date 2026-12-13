#!/bin/bash
# PortMaster integration adapted from Dan MacDonald's cuzebox-ex fork.
# Also works directly without PortMaster (including an optional ROM argument).
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)" || exit 1
APP_DIR="$SCRIPT_DIR/CUzeboxEX"
BIN="$APP_DIR/cuzebox"

if [ ! -x "$BIN" ]; then
	echo "CUzeboxEX binary not found: $BIN" >&2
	exit 1
fi

controlfolder=""
for candidate in /opt/system/Tools/PortMaster /opt/tools/PortMaster \
    "${XDG_DATA_HOME:-$HOME/.local/share}/PortMaster" /roms/ports/PortMaster; do
    if [ -f "$candidate/control.txt" ]; then
        controlfolder="$candidate"
        break
    fi
done
if [ -n "$controlfolder" ]; then
    source "$controlfolder/control.txt"
    if [ -n "${CFW_NAME:-}" ] && [ -f "$controlfolder/mod_${CFW_NAME}.txt" ]; then
        source "$controlfolder/mod_${CFW_NAME}.txt"
    fi
    get_controls
    export SDL_GAMECONTROLLERCONFIG="${sdl_controllerconfig:-${SDL_GAMECONTROLLERCONFIG:-}}"
fi

# SDL handles controllers itself; no joy.gptk or compat binary is needed (gptokeyb is optional, below).
# Keep config.cfg beside the binary, as in the standalone launcher.
export SDL_GAMECONTROLLERCONFIG_FILE="${SDL_GAMECONTROLLERCONFIG_FILE:-$APP_DIR/gamecontrollerdb.txt}"
export LD_LIBRARY_PATH="$APP_DIR/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$APP_DIR" || exit 1
if [ -n "$controlfolder" ]; then
    # Run cleanup even when the emulator returns an error.
    trap 'status=$?; trap - EXIT; pm_finish; exit "$status"' EXIT
    # Optional, from Dan MacDonald's launcher (PR #10): gptokeyb turns pad
    # input into keys and mouse, which some ROCKNIX setups need for the analog
    # stick in the GUI. Off by default, because SDL already reads the pad and
    # both together send every press twice. Turn it on by putting a joy.gptk
    # mapping in CUzeboxEX/, or with CUZEBOX_GPTOKEYB=1 (gptokeyb's defaults).
    if [ -n "${GPTOKEYB:-}" ] && { [ -f "$APP_DIR/joy.gptk" ] || [ "${CUZEBOX_GPTOKEYB:-0}" = 1 ]; }; then
        if [ -f "$APP_DIR/joy.gptk" ]; then
            $GPTOKEYB "cuzebox" -c "$APP_DIR/joy.gptk" &
        else
            $GPTOKEYB "cuzebox" &
        fi
    fi
    pm_platform_helper "$BIN"
    "$BIN" "$@"
    exit $?
fi
exec "$BIN" "$@"
