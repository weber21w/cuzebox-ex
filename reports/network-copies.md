# Audit g2: game-vendored CUzeBox-EX copies vs GitHub main (66ce520)

Copies covered: 9, 10, 17, 18, 19, 21, 23, 24, 44, 45, 47, 48, 49, 50, 51.
Diffs: `/tmp/claude-1000/s/283709707926/scratchpad/diffs/`. Nothing was modified in the copies or in ~/dev/cuzebox-ex.

How I checked: I hashed every diff file to remove duplicates, which left about 70 distinct diffs. I re-diffed the large CONFLICT files with `--strip-trailing-cr`. I compared the identifiers in each copy against main, checked git blob hashes against all refs (`git rev-list --objects --all`), and compared the third_party/uzenet files with every uzenet snapshot under ~/dev/uzenet-master and ~/dev/uzebox-master.

Most of the big CONFLICT counts are only CRLF line endings:
- cu_types.h (554 lines in 11 copies) is identical to its base apart from CRLF.
- cu_spir.c (774 lines) is CRLF plus one real 3-line change (A1).
- main.c in copies 21 and 45 (about 14k lines) is CRLF plus a few hack lines (see C).

---

## (A) Genuinely missing. Should be merged.

### A1. SPI RAM reset re-inflates the configured size (bug fix, SPI RAM)
- **Copies:** 9, 17, 18, 21, 23, 24, 44, 45, 47, 48, 49. All have the same file, mtime 2026-10-14. Example: `/home/datastream/dev/uzenet-master/client-programs/RCF1/build/emulator-sd/cu_spir.c`
- **File:** cu_spir.c, `cu_spir_reset()`
- **Bug on main:** `cu_spir_reset()` sets `spir_state.size = saved_alloc` (the heap capacity), not the configured size. `cu_spi_reset()` runs this on every AVR reset. main.c also calls `main_apply_spiram_policy()` → `cu_spir_set_size()` and then `cu_spir_reset(0)` straight after (main.c ~7759, 8292, 9271). That causes two problems:
  - `set_size(0)` (no SPI RAM) gets silently re-enabled.
  - After a ROM with a larger chip (for example 128 banks), a 64K ROM gets the old size, the wrong `addr_mask`, and **3 address bytes instead of 2**, which breaks 23LC512-style addressing.
- **Fix:** the copy saves `spir_state.size` and restores it instead of the capacity. `git log -S saved_size --all` finds nothing, so this fix was never on any branch.
- **Port:** a clean patch against main is at `/tmp/claude-1000/s/283709707926/scratchpad/g2/spir_reset_preserve_size.patch`. Use it rather than the raw diff `/tmp/claude-1000/s/283709707926/scratchpad/diffs/9_cu_spir.c.diff`, which is a whole-file CRLF diff with the real hunk around lines 113–128.

### A2. MegaBomber debugger API additions (debugger and API only; no emulation change)
- **Copy:** 19. `/home/datastream/dev/uzebox-master/demos/MegaBomber/build/network-emulator`, files dated 2026-12-14, the newest of this group.
- **Diffs:** `/tmp/claude-1000/s/283709707926/scratchpad/diffs/19_cu_avr.c.diff`, `/tmp/claude-1000/s/283709707926/scratchpad/diffs/19_cu_avr.h.diff`, `/tmp/claude-1000/s/283709707926/scratchpad/diffs/19_api_server.c.diff`
- **What it adds** (none of these identifiers exist on main):
  - `WATCH VALUE <slot> <value|OFF>`: a watchpoint fires only when the byte read or written equals the value. Adds `cu_avr_watchpoint_value()`, `watch_value_enabled[]` and `watch_value[]`. Disabling a slot clears it.
  - `STATUS` adds `live_flash_crc32` (CRC of crom[0..61439]) and `live_boot_crc32` (CRC of the 4K bootloader area). This is useful for verifying bootloader and BootJacker flash writes. It needs `#include "cu_ufile.h"`. The `--pos` trick for stripping the closing brace must be re-checked against main's `api_handle_status` buffer code.
  - The `READ` reply adds a `"frame"` field.
- **Do not port as is:** the `MB_TEST_TRACE_SRAM` getenv filter in `cu_avr_debug_mem_refresh` is a hack. If the address filter is wanted, expose it as an API argument to the memory trace instead (see D2).

---

## (D) Unsure. Needs a decision before it is dropped or kept.

### D1. STACK_PROBE: minimum SP / stack high-water mark (debugger)
- **Newest copy:** 51, `/home/datastream/dev/uzenet-master/client-programs/Zombienator/build/network-stack/emulator`. Also in 9, 17, 18, 21, 23, 24, 44, 45, 47, 48 with the same content.
- **Diffs:**
  - stack part of `/tmp/claude-1000/s/283709707926/scratchpad/diffs/51_cu_avr.c.diff`: the `stack_probe_*` statics and `cu_avr_stack_probe()`, plus the block after `cu_avr_exec()` in the ENABLE_DEBUGGER exec path.
  - `api_stack_probe` in `/tmp/claude-1000/s/283709707926/scratchpad/diffs/51_api_server.c.diff`
- **What it does:** tracks the lowest SP ≥ 0x100 with its PC and cycle. It ignores the transient state between the SPH and SPL writes by decoding `OUT`/`STS` to SPH/SPL, and also records the raw minimum.
- **Main today:** has nothing equivalent. `diagnostics.c` records SP per instruction in a ring buffer and has `DIAG_STACK_IRQ`, but has no minimum tracker.
- **Recommendation:** it is a useful game-dev feature. If kept, move it into `diagnostics_instruction()` behind `DIAG_CALL` so it costs nothing when off. In the copy it is an unconditional `if(stack_probe_enabled)` inside the debugger exec loop.

### D2. Memory-trace address filter (debugger)
- **Copy:** 19, part of `/tmp/claude-1000/s/283709707926/scratchpad/diffs/19_cu_avr.c.diff`
- **What it does:** limits the memory trace to a single SRAM address. Only worth keeping as an API option, not through the env var.

### D3. PACKET_INPUT API (test API)
- **Copy:** 47, `/home/datastream/dev/uzenet-master/client-programs/QuadraPong/default/test-emulator-source` (2026-12-10)
- **Diff:** `api_packet_input` hunks in `/tmp/claude-1000/s/283709707926/scratchpad/diffs/47_api_server.c.diff`
- **What it does:** `PACKET_INPUT port packet bits(16|32)` calls `cu_ctr_setslot_packet_override()` directly. Main's SET_INPUT and QUEUE_INPUT only take 16-bit SNES masks, so there is no API to inject a raw 32-bit packet (mouse or extended pads). It is small, harmless, and useful for automated tests.

### D4. Prototype UN adapter required a verified TLS peer before `ue_start`
- **Copy:** 49, `/home/datastream/dev/uzenet-master/client-programs/WolfenduinoEX/build/uzenet-emulator/cu_esp_un_net.c`, lines 99–101
- **What it does:** refuses to start a session (returns UE_BACKEND) unless link 0's SSL has `SSL_VERIFY_PEER`, `X509_V_OK` and a certificate. The rest of the prototype is superseded (see B).
- **Main today:** `ue_start` in cu_esp_uzenet_net.inc does not have this check, and neither does the canonical `uzenet-master/custom-firmware/firmware/un_net.inc`. So this was probably dropped on purpose to match the firmware. Listed only as a security-policy decision.

---

## (B) Already on main in another form
- **api_server/cu_avr NET_PROBE scripted UART fixture:** main has real PA7 flow control and UART timing in cu_esp_uzenet.c (`un_line_high`, UN_PA7_*) and cu_uart.c. See C1 for the fixture itself.
- **guicore.c `unused(enable)` → `(void)enable` (10 copies):** main restructured `guicore_setfullscreen` to use runtime `guicore_is_headless()`.
- **guicore.c headless palette init (47):** main's `guicore_init` headless path jumps to `palette:` and generates the palette.
- **Makefile `mkdir` → `mkdir -p` (9 copies):** main has `mkdir -p "$(OBD)"`.
- **cu_haptic.c HasRumble forced to 0 (17, 21, 23, 24, 44, 47, 49, 50):** a workaround for old SDL. Main gates it with `SDL_VERSION_ATLEAST(2,0,18)`.
- **cu_esp_net.c `if(!esp_state.async_sync_init)return;` in drain_events (18):** present on main at cu_esp_net.c:1111.
- **cu_esp_net.c Baud config → `uart_baud_bits_module` (49, 50):** main derives the divisor from baud_rate on every `cu_esp_reset_uart()` through `cu_uart_update_module_baud()`, which also handles U2X correctly.
- **TLS ClientHello ready immediately (49):** cu_esp_net.c:1835.
- **cu_esp_at.c reset_pin restored after `cu_esp_load_config`, SSL cert paths kept across reset, `cu_esp_reset_network()` (49):** all present on main (cu_esp_at.c ~785–864).
- **`cu_uart_pa7` PINA hook in cu_avr.c and cu_uart.c (49):** main has `cu_uzenet_pina` / `web_uart_pina` in the PINA read path.
- **cu_esp_at.c `unvarnished_end_cycle=0` and cu_uart.c `CU_ESP_PACKET_DELAY_CYCLES` for ESP-AT 2.3 (19):** present on main. The 19 test file is byte-identical to main.
- **WolfenduinoEX 49 prototype `cu_esp_un.c`, `cu_esp_un_net.c`, `cu_esp_un.h`, `uzenet/` dir, Makefile UN_CORE/OpenSSL rules:** the 2026-10-21 prototype of the Uzenet adapter. Superseded by main's cu_esp_uzenet.c, cu_esp_uzenet_net.inc and third_party/uzenet (same emulated-cycle PA7 and ticket design). Every `uzenet/*` file's blob already exists in cuzebox-ex git history.
- **third_party/uzenet/* in 10, 50 and 51; 50's snapshot.json; un_session.h, un_oob.c, un_pace.c, un_direct.c:**
  - These are older snapshots of the upstream library (`uzenet-master/custom-firmware`), dated 2026-10-20 and 2026-10-26. Main's snapshot is dated 2026-11-22.
  - No copy contains any identifier that is absent from main.
  - Barbarian (10): the unique un_endpoint.c, un_oob.c, un_client.h, un_endpoint.h and un_snapshot.h are strict subsets of later snapshots. They lack JNB snapshots, `game_failed`, `UE_SCORES` and the recovery gating that main has.
  - Barbarian's un_services.c, un_relay.c and un_game.c are byte-identical to main (classifier MISSING was a false positive).
- **browser_endpoint.c, browser_uart.inc, web_assets.h (50, 51):** all blobs are in git history (28a8ec5 and bd55361). Main has the profile-name EM_JS, the `web_net_tick` after a request, and the AT+UART_CUR set.
- **main.c in 21 (`PRAGE_START_PAUSED`):** main has `--paused`.
- **main.c in 45 (screenshot from `guicore_get_source_pixel`):** main has `main_capture_game_screenshot`.

## (C) Game-specific, debug or test hacks. Not for main.
- **C1. NET_PROBE scripted UART fixture.** Base version in 9, 17, 18, 21, 23, 24, 44, 45, 48 and 51. Variants:
  - 9 adds `np_controlled` and TXC|UDRE=96.
  - 47 adds a TCP `PEER` relay over 127.0.0.1 for 4-instance QuadraPong.
  - 48 adds an stderr overrun print.
  - 51 adds ACK reset and next-byte timing.

  The comment calls it a "Private emulator fixture". It replaces the ESP on UDR0, UCSR0A and PINA when active, its globals are declared under ENABLE_DEBUGGER while being used in ungated I/O paths, and it calls `abort()` on errors. If game-side UART tests still need it, keep it out of tree or rewrite it as a proper serial route.
- **cu_avr.c `PRAGE_SYNC_TRACE` getenv and fwrite on every sync edge (21):** PrimalRage debug.
- **frame.c `drop=FALSE; merge=FALSE;` forced (45):** match-screenshot hack.
- **`MB_TEST_NET_TRACE` stderr traces in third_party/uzenet/src/un_endpoint.c (19):** MegaBomber debug. If a real fix exists it belongs upstream in uzenet anyway.
- **`BARB diagnostic` fprintfs in cu_esp_uzenet_net.inc and Make_defines.mk `-O1 -g` (10):** Barbarian debug build.
- **`WOLF_UDP` counters and stderr report in cu_esp_uzenet_net.inc (50):** Wolfenduino debug.
- **cu_haptic.c rumble forced off:** a local SDL 2.0.10 build workaround (see B).

---

### Side notes
- `~/dev/cuzebox-ex` working tree has uncommitted changes to cu_esp_at.c, cu_uart.c and tests/serial_link/esp_uart_hotpath_test.c. They were not inspected because they are outside this group's scope.
- Local branch `consolidate/all-local-work-20261218` (= origin/main + slow-play + RJ01 merges) does not yet contain A1, A2 or any D item.
