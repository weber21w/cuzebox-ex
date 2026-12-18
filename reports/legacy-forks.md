# Audit: old local CUzeBox forks vs current GitHub main (om/ snapshot)

## Method

- Checked whether each fork has its own git history. None of the forks has a `.git` directory, so there are no unpushed commits to recover. Everything below comes from comparing source files.
- **Line check.** For each fork (`bin/novel.py`), I took every non-trivial source line that appears nowhere in main. I then removed lines that also appear in `cuzebox-stock` (the upstream baseline that main has since rewritten) or in the newest fork, `cuzebox-dev-green-led`. That leaves the lines each fork added that later forks and main don't have.
- **Function check.** For each fork (`bin/fns.py`), I listed every function definition and looked for it in all of main, including the tests and `microui` folders.
- **Name checks.** Compared these lists against main:
  - ESP AT commands: every command name in the old forks against main's `CU_AT_ENTRY` table.
  - API command names (`strcmp(cmd, …)`) and web server routes.
  - `FLAG_*` / `ENABLE_*` build flags.
  - Command-line options.
  - `config.cfg` keys.
  - The `TSYS` build targets.
  - Web debugger JavaScript function names.
  - Files under `tools/`, `tests/`, `microui/`, `packaging/` and `portmaster/`.
- Checked each green-led `.md` fix note against the identifiers it names, and against main's `tests/serial_link/tcp_serial_source_audit.py`, which checks for them.
- Timing and accuracy code (`cu_avr*.c/h`, `audio.c`, `frame.c`, `cu_spi*.c`, `cu_uart.c`): no fork has a timing, accuracy or optimization change that is missing from main. Two kinds of fork lines are absent from main:
  - Code from the time of the 2026-10-08 import that main later rewrote in its own commits. Examples: SPI moved into `cu_avr_spi.h`, Timer1/Timer2 fixes, the PINx toggle, opt-in audio cadence, and preserved ESP-AT deadlines.
  - Code from stock that main replaced.
- Main is a superset of these files in every fork.

## Summary

There are no lost timing fixes, accuracy fixes or optimizations. The only real gap is a small debugger/API feature set in `~/cuzebox-dev-green-led` (A1 to A3 below). Everything else is in main (B) or was deliberately replaced (C).

---

## (A) Missing from main and worth merging

### A1. FRAMEBUFFER_CAPTURE / READ / CLEAR API and web routes (green-led only)
- **Fork:** `~/cuzebox-dev-green-led`
- **Files:**
  - `api_server.c`:
    - `api_handle_image_capture(boole framebuffer)`, `api_handle_framebuffer_capture`, `api_handle_image_read`, `api_handle_framebuffer_read`.
    - The FRAMEBUFFER_* command handlers.
    - `framebuffer_width/height/format` added to the `GET_STATE` JSON.
  - `main.c`: `main_capture_bmp_region()` and `mainui_capture_framebuffer_bmp()`, declared in `mainui.h`. These crop the 624x225 game picture at x=8, y=20 of the 640x280 surface, with no HUD.
  - `web_server.c`: `start_image_stream()` and `start_framebuffer_stream()`, serving `/api/framebuffer.bmp` and `/api/framebuffer-download`.
  - `tools/cuzebox_web_debugger.py`: a proxy for the same routes.
  - `tools/test_framebuffer_api.py` and its Makefile test target.
  - `tools/test_web_debugger_bridge.py`: framebuffer assertions.
- **What it does:** a BMP of only the emulated picture, without the HUD, available through the API and HTTP for automated tests.
- **In main?** None of it. `git log -S FRAMEBUFFER_CAPTURE origin/main` finds nothing. Main's nearest equivalent is `SCREENSHOT_CAPTURE` together with `SCREENSHOT_SETTINGS PRESET RAW`. That is cycle-based and probably also HUD-free, so most of this capability may be covered already. The command names, the routes and the fixed 624x225 output are what's missing.
- **Not needed:** green-led's headless `guicore_build_palette()`. Main's headless path in `guicore.c` (around line 1145, `goto palette`) already builds the palette.
- **Port size:** small, about 150 lines of C plus the Python test. One option is to make FRAMEBUFFER_* aliases that call main's screenshot code with a fixed crop.

### A2. Breakpoint list with source locations, and SOURCE_BREAK TOGGLE (green-led only)
- **Fork:** `~/cuzebox-dev-green-led`
- **File:** `api_server.c`, about lines 1287 to 1320 and 2809 to 2816.
- **What it does:**
  - `BREAK LIST [START] [COUNT] SOURCE` (or `SRC`): each breakpoint also reports `mapped`, `file`, `line` and `path`, using `mainui_debug_source_lookup`, which main already has.
  - `SOURCE_BREAK <file> <line> TOGGLE`.
- **In main?** No. Main's help text and code accept only `BREAK LIST [START] [COUNT]` and `SOURCE_BREAK … [SET|CLEAR]`.
- **Port size:** small, about 60 lines in `api_server.c` plus the help string.

### A3. Web debugger page additions (green-led only)
- **Fork:** `~/cuzebox-dev-green-led`
- **File:** `tools/web_debugger/debugger.html`. Main's `web_assets.h` must be regenerated after any change, using `tools/web_assets_to_c.py`.
- **What it adds:**
  - A "Live Uzebox framebuffer" panel: `refreshFramebuffer`, `toggleFramebufferLive`, `setFramebufferRate`. Needs A1.
  - A "Run N frames" batch button (`runFramesBatch`), which uses the existing `RUN_FRAMES` command.
  - A breakpoints panel tied to source: `refreshBreakpoints`, `clearAllBreakpoints`, `showBreakpointSource`, `applySourceBreakpointMarkers`, `sourceBreakpointKey`, `sourceBasename`. Breakpoint markers appear in the source view and toggle on click. Needs A2.
  - `common.css`: a `.framebuffer-panel` style.
- **In main?** No. Every other page (`sd`, `audio`, `serial`, `network`, `controls`, `index`, `common.js`) has no functions that are missing from main.
- **Port size:** small to medium, about 40 lines of JavaScript and HTML. Main's `debugger.html` has changed since, so this has to be merged by hand.

### A4. Lightgun and mouse cursor handling (optional, minor UX)
- **Fork:** `~/uzebox-master/tools/cuzebox-lightgun`
- **Files:**
  - `cu_gun.c`: `cu_gun_one_time_init`, a 14x14 red crosshair made with `SDL_CreateColorCursor`, shown while the gun is enabled.
  - `cu_mouse.c`: `SDL_ShowCursor(SDL_DISABLE)` while the SNES mouse is active, and `cu_mouse_get/set_trap_host_cursor`.
- **In main?** Main has none of `SDL_ShowCursor`, `SDL_SetCursor` or `SDL_CreateColorCursor`. Main's light-gun emulation itself is newer and better: it samples the framebuffer through `cu_gun_build_packet` instead of `SDL_RenderReadPixels`.
- **Port size:** tiny, about 30 lines. It's a nice-to-have, not a functional gap.

---

## (D) Unsure or worth noting

- **D1. UART debugger work planned but never written.** `UART_CHECKPOINT_STATUS.md` in green-led says that work was "not present in the mounted workspace". It covered:
  - UART byte history with PC and beam position.
  - Byte, string and error break triggers.
  - FIFO high-water marks.
  - Clicking a UART event to jump to its position.
  - A `FLAG_UART_DEBUG` build flag.

  It isn't in any fork, so nothing is lost. Main has some of it already: `SERIAL_TRACE`, `TCP_DIAG`, logic capture of UART TX/RX, and the queue high-water counters in `TCP_DIAG`. The rest would be new work.
- **D2. Android port.** `~/uzebox-master/tools/cuzebox-android-master` is artcfox's 2017 Android Studio/NDK wrapper (`SDLActivity`, `CUzeBoxActivity`, `ExtractAssets`) around an older upstream CUzeBox core. Its core changes are only:
  - `cu_avr_reset(bootpri)`, which main replaced with `cu_avr_autofuse`.
  - The old watchdog and CMD59 CRC behaviour, which main has in better form.

  Main has no Android build. Only port it if an Android release is wanted; that would be a separate packaging project.

---

## (B) Already in main

| Item (fork) | Where it is in main |
|---|---|
| HSYNC-polled UART, TCP as a passive endpoint (green-led `HSYNC_POLLED_UART_TCP.md`) | `cu_esp_endpoint_host_tick` (`cu_esp.h`, `cu_esp_net.c`), called once at frame entry; enforced by `tests/serial_link/tcp_serial_source_audit.py` |
| Poll-buffered raw TCP UART: one-byte UDR buffer for raw endpoints, binary not sent to the AT parser (`POLL_BUFFERED_TCP_UART_FIX.md`) | `cu_uart.c` raw-endpoint path ("A raw endpoint is the device on the far side…"), `cu_uart_emit_tx_byte` |
| TCP serial link fixes: async connect completion, FAST mode 29760 cycles per byte, TXC interrupt only when TXCIE0 is set, larger Serial window (`SERIAL_TCP_LINK_FIX.md`) | `cu_avr.c:1084` TXCIE0 gate; `cu_uart_get_bit_cycles` / `cu_uart_get_frame_bits`; `tests/serial_link/uart_timing_test.c`, `uart_irq_mask_test.py` |
| ESP-preserving UART endpoint; the unified-UART rewrite reverted (`ESP_PRESERVING_UART_ENDPOINT.md`) | Same as above. The audit asserts `cu_uart_get_next_event_delay` is not in `cu_uart.c` or `cu_avr.c` |
| TCP serial diagnostics: CSV log, service-gap rows, RESET TCP STATS and FLUSH TCP LOG buttons (`TCP_SERIAL_DIAGNOSTICS.md`) | `cu_esp_net.c` (`tcp-serial-…csv`, `SERVICE_GAP`), `microui/mui_integration.c`, `TCP_DIAG` API, `tools/analyze_tcp_serial_logs.py` |
| Cross-platform video capture: yuv420p, avc1, faststart, `_popen`, `~capturemux.err`, `VideoDumpResetFirst` (`VIDEO_CAPTURE_CROSS_PLATFORM_FIX.md`) | `avconv.c`, `configcfg.c` |
| Audio spectral debugger: Hann FFT, centroid, autocorrelation pitch, DAC cadence (`AUDIO_SPECTRAL_DEBUGGER.md`) | `tools/web_debugger/audio.html` |
| `.diff` patch files in green-led (unified UART, hsync, diagnostics, serial-link, irq-ui, esp-preserving) | Applied or superseded as listed above |
| TCP serial client/server mode and auto-reconnect (green-led, LINK) | `tcp_serial_mode`, `tcp_serial_auto_reconnect`, `CU_ESP_TCP_SERIAL_STATE_RETRY_WAIT`, LOCAL SERVER / LOCAL CLIENT / LOCAL PAIR presets |
| Per-ROM input profiles and debugger profiles (green-led) | `main.c` `main_input_profile_dir`, `mainui_input_profile_*`, `DEBUG_PROFILE` |
| Atomic config writes using a temp file and rename (green-led) | `configfile_replace()` (`configfile.h`) |
| SD file logging and `SdAllowNewFiles` (green-led `filesys.c`) | `filesys.c` in main has more logging, plus `cu_vfat` refused-write notices |
| ESP soft-AP choice from the .uze header (`main_apply_esp_softap_policy`) | `main.c` around line 7708, `pdefault & PERIPHERAL_ESP8266_AP` |
| Bootloader-only ROM gets boot priority (`main_file_prefers_bootloader`) | `main.c` around line 8227 `*bootpri = hasboot && !hasgame`, plus `cu_avr_autofuse` |
| SRAM and IO watchpoints (LINK, NEW `cu_avr_watch_event`) | `watchpoints_armed` and `WATCH SET/GUARD` (including SPIRAM) in `cu_avr.c` and `api_server.c` |
| Savestates that include VFAT and ESP state (LINK, NEW) | `savestate.c` `vfat_size`, ESP sanitizing |
| UART backend routing (host serial, TCP, MIDI, loopback) and serial trace export (NEW) | `cu_uart_backend_read`, `cu_uart_loopback_read`, `cu_esp_serial_midi_read`, `SERIAL_TRACE EXPORT` |
| RF-modulator and black-and-white pre-filters, `AUDIO_MONITOR_WIDE`, generic window icon, GUI themes (NEW, LINK) | `filters.h`, `audio.c`, `guicore.c`, `themes/` |
| ESP-AT: every command in every fork's dispatch (CIPSSL*, CIPRECV*, CIPBUFRECV*, CWDHCPS, SYSGPIO*, SAVETRANSLINK, MQTT…) | `cu_esp_at.c` `CU_AT_ENTRY` table (102 commands) and `cu_esp_at23.inc` |
| ESP networking: ALPN, PSK, UDP mode 1/2 latching, async connect jitter, DNS jobs, ICMP ping, TCP_NODELAY, `EmulationModel` setting | `cu_esp_net.c` (`SSL_set_alpn_protos`, `ssl_psk_key`, `udp_mode1_latched`, `cu_ping_icmp_impl`, `emulation_model`) |
| ESP reset pin, UART log and playback, fake AP list, boot banner | `cu_esp_reset_pin`, `uart_logging_fname`, `uart_playback_fname`, `cu_esp_data.c` |
| Light gun (lightgun fork) | `cu_gun.c` (`cu_gun_build_packet`, `cu_gun_sense_window_position`) and input topology |
| SNES mouse with sensitivity cycling | `cu_mouse.c` `cu_adjust_mouse_scale` |
| Uzebox keyboard: LCTRL+F1 bypass, device ID and firmware replies | `cu_kbd.c` (`cu_kbd_bypassed`, `KBD_SEND_DEVICE_ID`), `cu_ctr.c` |
| Rumble (k64, esp8266-main) | `cu_haptic.c` (`SDL_HapticRumblePlay`, `SDL_GameControllerRumble`, `cu_hap_from_uzebus`) |
| Multitap active slot (k64) | `cu_multitap.c` `cu_multitap_get_active_slot` |
| Extended .uze header: `psupport` 0x152, `desc`, `pdefault` 0x193, `jamma` 0x194, `spiram_banks` 0x199, icon | `cu_ufile.c`, `tools/packrom` |
| SPI RAM size from the header, defaulting to 128K (k64 "64k" line) | `main.c` / `cu_spir.c` `cu_spir_set_size` |
| JAMMA rotate and flip display (esp8266, ROTATE-HACK) | `guicore.c` `guicore_set_jamma`, `JAMMA_ROTATE_*` / `JAMMA_FLIP_*` transforms |
| .uze icon as window icon (esp8266 `guicore_loadicon`, `logo.h`) | `guicore.c` `guicore_seticon_uze`, fallback generic icon |
| Whisper-port console output on 0x39/0x3A (esp8266 copy) | `cu_avr.c:1653` / `cu_avr.c:1658` |
| SDL gamecontrollerdb loading (stock `ginput_gctr_loadmappings`) | `ginput.c` `SDL_GameControllerAddMappingsFromFile` |
| Host serial port (stock `tty.c`) | ESP "Host Serial" route, `cu_esp_host_serial_start` (POSIX and Win32) |
| Audio filter state and ring size (green-led) | `audio.c` q15 HP/LP filters, `AUDIO_BUF_SIZE` 16384 |
| All `FLAG_*` / `ENABLE_*` flags, command-line options, config keys and the `osx` TSYS alias in every fork | All present in main |

## (C) Superseded, obsolete or throwaway

- **`~/dev/uzebox-master/demos/Zelda3/default/.build/cuzebox-oct8-src`:** byte-identical to the 2026-10-08 import commit `0b15c6c` apart from CRLF line endings. Nothing to recover.
- **`~/dev/uzebox-master/demos/PolePosition/default/cu-probe`:** a one-off headless harness for Pole Position.
  - `cu_profile.c` and `debug.c` are a standalone `main()` that records PC hit counts, minimum SP and sync deviation, and dumps rgb332 frames.
  - It also adds a `pole_probe()` call in `cu_avr_n.h`, hard-wired to that game's symbols.
  - Main covers this with `PROFILE` / `PROFILE_TOP` / `SCANLINE_PROFILE`, `diagnostics.c`, and headless builds.
- **`~/uzebox-master/tools/ROTATE-HACK`:** an experimental JAMMA rotate/flip using `SDL_RenderCopyEx` and a debug `printf`. Main's JAMMA transform supersedes it.
- **Old monolithic `cu_esp.c`** (`tools/esp8266`, `esp8266 (copy)`, `tools/cuzebox`, `cuzebox-lightgun`, `cuzebox-esp8266-main`): rewritten as `cu_esp_at.c` and `cu_esp_net.c` starting with `cuzebox-esp8266-64k`. Its only commands missing from main were stubs, and they were dropped on purpose in the 64k rewrite:
  - `CIPBUFRESET`, `CIPBUFSTATUS`, `CIPCHECKSEQ` ("NOT IMPLEMENTED"), and the empty `CIPSENDBUF`.
  - `CWSTARTDISCOVER` / `CWSTOPDISCOVER` (WeChat flag only).
  - `WAKEUPGPIO` (empty), `HOSTSERIAL` (empty).
  - `CWCOUNTRY`, which was an alias for `cwlapopt` and is now listed in main's AT 2.3 table.
- **`~/uzebox-master/tools/cuzebox`:** `cu_sstate.h` and `cu_avr_save_state()` were empty savestate stubs; main's `savestate.c` replaces them. Its old keyboard, mouse and `logo.h` are superseded.
- **Legacy Uzem `input.cap` capture and replay** (`capture_inputs`, `capture_replay`; every fork through green-led): dropped on purpose. Main's `capture.c` says "Versioned input movies (legacy Uzem captures are not supported)" and uses `INPUT_MOVIE` instead.
- **Old `cu_vfat` helpers** (`cu_vfat_belongs`, `tohost`, `findbypos` and others; stock through 64k-NEW) and the stock `frame_line32*` renderer: rewritten in main (sparse-sector VFAT, a new `frame.c`).
- **Old single-client API server and ESP helpers** (`api_accept_client`, `cu_esp_parse_optional_link_prefix`, `cu_esp_service_net_state`, `cu_udp_bind_any`, `inet_pton` shim; 64k-NEW and LINK): refactored. Green-led had already dropped them, and main now has a multi-client API.
- **The "UNIFIED_UART_CORE" design** (green-led `.md` and `.diff`): reverted on purpose by `ESP_PRESERVING_UART_ENDPOINT.md`. Main follows the preserving design, and its audit test enforces that.
- **Not code:** green-led and LINK hold user data that is not emulator code. Keep it if wanted, but it doesn't belong in the repo:
  - `cheats/cheats_Uze2A03.cfg`, `profiles/`, `roms/`, `savestates/`, `screenshots/`
  - Catacombs CSV traces and the `*VALIDATION.txt` files
  - `*.bak`, `*.orig` and `stubs/SDL2` (64k-NEW)

## Side note for the BootJacker / fuse question

Main already stores fuse bytes:
- `cu_types.h` has `cpu_state.fuse[4]`.
- `cu_avr_autofuse()` sets the Uzebox defaults low=0xD7, high=0xD2, ext=0xFF.

Only `BOOTRST` is acted on. Reading fuses from code (`LPM` with `SPMCSR` BLBSET set) is not emulated. That read would be the only new branch, and it sits inside the `LPM` handler, which already branches on `SPMCSR` for SPM. It would not touch the hot path.
