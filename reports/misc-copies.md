# Group 3 audit: copies 7, 11, 14, 15, 16, 22, 25, 26, 27, 30, 32, 41, 42 vs GitHub main (66ce520)

Method: classified.json diffs, then CR-stripped diffs (copies 14 and 30 are CRLF), a check of every added line against om/, and full-tree `diff -r` of copies 22, 32 and 30 against their base or backup commit. Remote name in ~/dev/cuzebox-ex is `gh`, not `origin`.

## Slow-play: idx 22 vs idx 32 vs backup branch

- **idx 32 (`~/dev/uzebox-master/tools/CUzeboxEX`) is byte-identical to `gh/backup/slow-play-20261218` (cda4852)** for every source file (full-tree `diff -r`). The only extras are runtime files: an empty `cheats/`, a user `config.cfg` and `tools/__pycache__`.
- **idx 22 (PrimalRage sync-test) is an older snapshot of the same work, not a newer one.** Its slow-play files are byte-identical to cda4852: configcfg.c/h, microui/mui_integration.c, packaging/config.default.cfg, readme.md, tests/gui/video_settings_regression.c, documentation/emulation-speed.md, tools/test_emulation_speed.py, tools/web_debugger/controls.html and web_assets.h. The slow-play parts of main.c and api_server.c also match. It does not have the three later additions that cda4852 has: MCU_RESET, the ESP pre-guard and its test. Its only extra is a PrimalRage trace hack in cu_avr.c (C, below). Its Dec 17 date comes from that cu_avr.c edit.
- **Newest and most complete: `gh/backup/slow-play-20261218` (cda4852) = idx 32.** Port from git, not from either copy.

## (A) Missing from main: merge

### A1. Emulation speed / slow play (25/50/75/100%)
- Source: `gh/backup/slow-play-20261218` (cda4852); same as `~/dev/uzebox-master/tools/CUzeboxEX`.
- Files: main.c, mainui.h, configcfg.c/h, api_server.c (EMU_STATUS `emulation_speed`/`effective_emulation_speed`, EMU_SET `emulation_speed`), microui/mui_integration.c (EMULATION SPEED popup), packaging/config.default.cfg (`EmulationSpeed=100`), tools/web_debugger/controls.html, web_assets.h (regenerate it, don't patch it), readme.md, documentation/emulation-speed.md, tools/test_emulation_speed.py, tests/gui/video_settings_regression.c.
- What it does: gates emulated frames inside the 60 Hz host loop (`main_speed_phase`) and mutes live audio. Netplay, movie replay, fast-load and headless unthrottled runs are forced to 100%. Video export stays at normal speed.
- Port: `git -C ~/dev/cuzebox-ex diff 70a80ad cda4852 -- <files above>`. Same content as diffs/32_{main.c,api_server.c,configcfg.c,configcfg.h,mainui.h,microui_mui_integration.c,packaging_config.default.cfg,readme.md,tools_web_debugger_controls.html,tests_gui_video_settings_regression.c}.diff plus the two new files.
- Expect conflicts in main.c (main_loop, main_nolimit) and api_server.c (EMU_STATUS format string, HELP string), because main has changed both since.

### A2. `MCU_RESET [APP]` API command (bootloader-friendly warm reset)
- Source: cda4852 (also idx 32). Not in idx 22, not on main (`git log -S MCU_RESET` finds only cda4852).
- Files: api_server.c (command and HELP entry), main.c (`mainui_reset_mcu()`), mainui.h, documentation/api-run-control.md.
- What it does: resets the MCU and pauses at the reset vector without reloading the ROM file, so self-programmed flash, SPI RAM and the SD card survive. `APP` calls `cu_avr_autofuse(FALSE)` to boot application-first. **This is directly useful for BootJacker and bootloader testing.**
- Port: the MCU_RESET hunks of `git diff 70a80ad cda4852 -- api_server.c main.c mainui.h documentation/api-run-control.md` (diffs/32_api_server.c.diff, 32_main.c.diff, 32_mainui.h.diff, 32_documentation_api-run-control.md.diff). Every helper it calls exists on main (main_avr_reset, main_netplay_runtime_reset, mainui_debug_nav_clear, cu_avr_autofuse).

## (D) Unsure: your decision

### D1. `STACK_PROBE [CLEAR]` API: stack low-water mark
- Source: `~/dev/uzebox-master/demos/GoldenAxe/build/golden-axe/native-stack-emulator/emulator` (idx 15, Nov 17). The same code is in idx 14.
- Files: cu_avr.c (`cu_avr_stack_probe()` and a per-instruction sampler next to the profiler) and api_server.c.
- What it does: records the minimum SP, with its PC and cycle. It skips the transient between SPH and SPL writes (decodes OUT/STS to SPH/SPL). Nothing on main does this; main has only a `stack_high_write_with_interrupts` diagnostic.
- Cost: one extra branch per instruction, in ENABLE_DEBUGGER builds only. Code style is quick-hack; tidy before merging.
- Port: diffs/15_cu_avr.c.diff and diffs/15_api_server.c.diff.

### D2. Uzem-compatible legacy `.cap` input record/replay
- Source: `~/dev/uzebox-master/demos/DoomNew/flash_test/uzenet_emulator/emulator/capture.c` (idx 14, Oct 22). This implementation was never committed.
- What it does: 2-byte-per-frame player-one input, compatible with Uzem.
- Main replaced it with CZINPUT v1-v4 and refuses legacy `.cap` ("legacy .cap is not supported"), yet its file dialog still lists `.cic;.cap;*`. Merge only if you want Uzem `.cap` interoperability, for example as an import path.
- Reference: `/tmp/claude-1000/s/283709707926/scratchpad/g3/d14/capture.c.diff` (CR-stripped).

### D3. Realistic 2-byte UART RX FIFO and shift register for the TCP-serial route (borderline C)
- Source: `~/dev/uzenet-master/build/radio-447443-20261127/emulator-wire-bench/cu_uart.c` (idx 41, Nov 27, 637 cycles per byte). idx 42 is the same code at 959 cycles per byte.
- What it does: models two RX bytes plus an in-flight shift byte, with DOR0 overrun. It is labelled "Isolated Radio replay build", hard-codes the byte period instead of deriving it from UBRR, and takes over all TCP-serial reads. It is a bench experiment as written.
- Merge only if you want hardware-accurate RX overrun on TCP serial; it would need a rewrite to use the UBRR-derived period.
- Port reference: diffs/41_cu_uart.c.diff, `radio_wire_*` hunks only. Its other hunks are already on main.

## (B) Already on main
- idx 7 (cuzebox-ex-uzenet-84ab482e worktree): HEAD 70a80ad is an ancestor of main. All 28 modified and untracked files are identical to main or are older drafts: docs wording, test_uzenet.py without `--sanitize` or the portable regressions, avr_probe without RESULT=0x10, test_uzenet_room.py with a 20 s deadline. The untracked un_boot_pace, un_boot_stream and un_browser files are identical to main. The `cuzebox-*` files are build outputs.
- idx 11 (BootloaderUzenet timer-flags `after`): an older draft of documentation/avr-hardware-options.md, before Timer2. Main has the SBI/CBI timer-flag fix and Timer2 normal mode.
- idx 14, cu_avr.c: Timer1 TCNT1-write compare block, normal-mode OCR1A/B matches, OCR1xH latch and OCR1xL commit, TIMSK1 re-eval, whisper `FLAG_PRINTF_WHISPER` gating with the fallthrough fix, the source-step hooks, and `cu_avr_timer1_*compare_block` save support. All are on main (om/cu_avr.c around 373-840 and 1405-1470). The copy's SPI code is older than main's cu_avr_spi.h.
- idx 14, other files: headless offline audio (`audio_set_headless`), `ScreenshotIncludeGui` and `guicore_capture_game_pixels`, `ResidentBootloader` defaulting on, `SOURCE_STEP`, the debugger step-mode and step-busy UI (decoded from web_assets.h), the microui container-ID scroll-drag fix, file-dialog scroll reset and content_size, `--unthrottled`, the RGB30 L1+R1+Start menu chord and Start+Select quit (shortcuts.md), and the rgb30 Makefile target.
- idx 22 and 32, cu_uart.c, cu_esp_at.c and esp_uart_hotpath_test.c: the ESP-AT 2.3 20 ms escape pre-guard and its test are on main (om/cu_uart.c:1209, test lines 208-215).
- idx 30 (Zelda3 cuzebox-latest-src): a git checkout of 7f2332c whose only changes are CRLF line endings. A full-tree CR-stripped diff against 7f2332c shows no differences apart from cuzebox.exe. Every MISSING and CONFLICT row for it is a line-ending artifact.
- idx 41 and 42, the non-FIFO hunks: `CU_ESP_PACKET_DELAY_CYCLES`, the profile pre-guard, and `unvarnished_end_cycle = 0` in cu_esp_at.c are all on main.

## (C) Not for main
- idx 15 and 16, cu_ctr.c: removes `cu_ctr_mfilt()`, the filter for impossible Up+Down and Left+Right combinations, to send raw pad bits for a GoldenAxe test. Could become an opt-in setting, but as written it is a global behaviour change.
- idx 14, `NET_PROBE` API and the `np_*` UART fixture in cu_avr.c, which hooks the PA7/UDR0/UCSR0A paths: a private DoomNew netplay fixture.
- idx 22, cu_avr.c: `PRAGE_SYNC_TRACE` and `PRAGE_STATE_*`, getenv-driven PrimalRage traces that also write game SRAM.
- idx 25, 26 and 27, cu_avr.c and capture.c: `worldaudit_emit` with `WORLD1_AUDIT` and hard-coded SpiRamTiles PCs and frames, plus `logic_fixture_observe` with `LOGIC_FIXTURES` (idx 25 only, the newest).
- idx 25 and 26, api_server.c: `AUDIT_STATE SAVE|LOAD path [pc bin]`, self-labelled "Private ... Not shipped". Main has slot-based `SAVESTATE`; a path-based save-state command could be a separate future feature.
- idx 22 and 32: `config.cfg`, `cheats/` and `__pycache__` are runtime artifacts.

## Port checklist
1. A1 slow play and A2 MCU_RESET, both from `gh/backup/slow-play-20261218` (cda4852). Use only the MCU_RESET and slow-play hunks; skip the cu_uart.c, cu_esp_at.c and esp_uart_hotpath_test.c hunks, which main already covers. Regenerate web_assets.h.
2. Optional: D1 STACK_PROBE (diffs/15_*). Decide on D2 and D3.
