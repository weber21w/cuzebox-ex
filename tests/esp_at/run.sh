#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="${TMPDIR:-/tmp}/cuzebox-esp-at-$$"
CC_BIN="${CC:-gcc}"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/include/SDL2"
cat > "$TMP/include/SDL2/SDL.h" <<'EOF'
#ifndef SDL_H_
#define SDL_H_
#include <stdint.h>
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Surface SDL_Surface;
typedef struct SDL_Thread SDL_Thread;
typedef struct SDL_mutex SDL_mutex;
typedef struct SDL_cond SDL_cond;
typedef union SDL_Event { uint32_t type; uint8_t padding[64]; } SDL_Event;
typedef int SDL_Keycode;
typedef int SDL_Scancode;
typedef int32_t SDL_JoystickID;
typedef uint16_t SDL_Keymod;
typedef struct SDL_Rect { int x,y,w,h; } SDL_Rect;
typedef struct SDL_AudioSpec { int freq; uint16_t format; uint8_t channels; uint8_t silence; uint16_t samples; uint16_t padding; uint32_t size; void (*callback)(void*,uint8_t*,int); void *userdata; } SDL_AudioSpec;
typedef uint32_t SDL_AudioDeviceID;
#define SDL_NUM_SCANCODES 512
#endif
EOF
read -r -a EXTRA <<< "${EXTRA_CFLAGS:-}"
COMMON=(-std=gnu17 -O2 -ffunction-sections -fdata-sections -DTARGET_LINUX -DENABLE_ESP=1 -DHEADLESS=0 -I"$TMP/include" -I"$ROOT" "${EXTRA[@]}")
"$CC_BIN" "${COMMON[@]}" "$ROOT/tests/esp_at/at23_regression.c" -Wl,--gc-sections -pthread -o "$TMP/at23_regression"
"$TMP/at23_regression"
"$CC_BIN" "${COMMON[@]}" -c "$ROOT/cu_esp_net.c" -o "$TMP/cu_esp_net.o"
"$CC_BIN" "${COMMON[@]}" "$ROOT/tests/esp_at/network_regression.c" "$TMP/cu_esp_net.o" -Wl,--gc-sections -pthread -o "$TMP/network_regression"
"$TMP/network_regression"
# Hardware-measured Wi-Fi/connect/TLS timing on emulated time. The ESP AP
# module without SoftAP supplies the LAN stubs and the association timers.
TLS_FLAGS=()
if pkg-config --exists openssl 2>/dev/null; then TLS_FLAGS=(-DENABLE_OPENSSL=1 $(pkg-config --cflags --libs openssl)); fi
"$CC_BIN" "${COMMON[@]}" "$ROOT/tests/esp_at/net_timing_regression.c" "$ROOT/cu_esp_ap.c" "${TLS_FLAGS[@]}" -Wl,--gc-sections -pthread -o "$TMP/net_timing_regression"
env -u CUZEBOX_ESP_FAST_NET "$TMP/net_timing_regression"
CUZEBOX_ESP_FAST_NET=1 "$TMP/net_timing_regression" fast
"$CC_BIN" "${COMMON[@]}" "$ROOT/tests/esp_at/mqtt_regression.c" "$TMP/cu_esp_net.o" -Wl,--gc-sections -pthread -o "$TMP/mqtt_regression"
"$TMP/mqtt_regression"

"$CC_BIN" "${COMMON[@]}" "$ROOT/tests/esp_at/savestate_legacy_regression.c" "$ROOT/savestate.c" -Wl,--gc-sections -pthread -o "$TMP/savestate_legacy_regression"
"$TMP/savestate_legacy_regression"

"$CC_BIN" "${COMMON[@]}" -DENABLE_ESP_SOFTAP=1 "$ROOT/tests/esp_at/softap_pair_regression.c" "$ROOT/cu_esp_net.c" "$ROOT/cu_esp_ap.c" "$ROOT/cu_esp_data.c" -Wl,--gc-sections -pthread -o "$TMP/softap_pair_regression"
"$TMP/softap_pair_regression"
