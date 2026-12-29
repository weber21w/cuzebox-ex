# Hardware diagnostics and automatic failure capture

These debugger tools are **off by default**, session-only, and independent of
game-specific memory layouts. Enable them in the native debugger under
**Hardware diagnostics / failure capture**, in web Controls, or through the
localhost API. They observe emulation without changing hardware behavior.

## Observations and masks

`DIAGNOSTICS ENABLE` starts a bounded event history. `DISABLE` stops warnings
unless failure capture remains armed. `STATUS` reports counts, masks, the
`first_event` sequence still retained, recorder status, and the last bundle
path (UTF-8 encoded as `bundle_path_hex`). `READ <sequence>` returns one event.
`CLEAR` clears history while disarmed.

Events report the instruction's **word PC**, wrapping 32-bit AVR cycle, frame,
raster row/beam position, detail value, and repetition count. Source line/file
index is included when ELF source information is available; resolve the index
with `SOURCE_LIST`. Bundle events include source paths. Adjacent identical
observations at the same PC within a frame are coalesced.

| Bit / value | Observation | Detail / interpretation |
| --- | --- | --- |
| 0 / 1 | SPI write collision | Attempted byte; a write during an active, enabled transfer (or within the real ATmega644 1-cycle post-`SPIF` shift-register release tail — i.e., `OUT SPDR → OUT SPDR` with fewer than 17 gap cycles / 18 clocks write-to-write at `fosc/2`, such as `spiram.s` when `-Wl,--relax` turns `call spiram_address` into `rcall`) is rejected by the hardware and sets `WCOL`. `OUT SPDR → IN SPDR` still completes after 16 gap cycles. |
| 1 / 2 | Unread SPI receive | Previous receive byte overwritten before an SPDR read. Write-only traffic may intentionally do this. |
| 2 / 4 | UART overrun | Dropped loopback byte, or zero for a modeled RX deadline overrun. Uses the existing UART overrun model. |
| 3 / 8 | Stack high write with interrupts enabled | SPH value. The usual CLI / SPH / saved-SREG / SPL sequence is allowed. |
| 4 / 16 | Unusual sync interval | Cycles between falling edges outside 800–1000 or 1700–1950 cycles. A Uzebox half/full-line heuristic, not a universal television-validity check. |
| 5 / 32 | Watchdog reset | WDTCSR, observed before reset. Intentional soft resets are common. |
| 6 / 64 | Guarded memory access | Address violating an existing `WATCH GUARD`. Ordinary watchpoints do not trigger capture. |
| 7 / 128 | Replay failure | Zero; consult movie status for details. |
| 8 / 256 | Assertion failure | Caller-defined numeric ID from a harness or manual capture. |
| 9 / 512 | SPI used by an interrupt mid-transfer (`spi_interrupt_mid_transfer`) | Word PC of the code the interrupt stopped. Raised once per interrupt, at the interrupt's SPDR write, when the stopped code had an SPI byte in flight or SPI RAM selected (CS low). Mode 748-style drawing interrupts that read SPI RAM corrupt a main-program transfer this way. |
| 10 / 1024 | Stack below floor (`stack_below_floor`) | SP value. Needs `STACK_PROBE FLOOR`; see [api-stack.md](api-stack.md#stack-floor). |
| 11 / 2048 | Dual SPI chip-select (`spi_dual_cs`) | Byte written to `SPDR` while both `PA4` (`SPI_RAM_CS`) and `PD6` (`SD_CS`) are active LOW simultaneously, causing MISO bus contention on real hardware. |
| 12 / 4096 | Open-drain line driven HIGH (`open_drain_driven_high`) | Pin ID (`0xA7` = `PA7`/ESP `GPIO0`, `0xD3` = `PD3`/ESP `RESET`). Driving either 3.3 V open-drain ESP line actively HIGH (`DDR=1, PORT=1`) instead of tri-stating (`DDR=0`) risks 5 V-into-3.3 V back-powering. |
| 13 / 8192 | Hyperkin optical SNES mouse timing (`mouse_timing_violation`) | Violation code (`1` = `LATCH` HIGH < 12 µs, `2` = `LATCH` LOW → 1st `CLK` < 12 µs, `3` = `CLK` LOW < 4 µs, `4` = word 0→1 bit 16→17 gap < 15.6 µs, `5` = byte 2→3 bit 24 gap < 15.6 µs). Optional `EMU_SET mouse_strict 1` also injects realistic shift-register bit-slip on violations. |
| 14 / 16384 | ESP8266 resource leak / heap OOM (`esp_resource_leak`) | Code (`1` = UMX1 session still open on BL6 entry, `2` = coprocessor still active on BL6 entry, `3` = simulated ESP8266 DRAM heap exhausted). |

`DIAGNOSTICS MASK <bits>` selects observations (default **32767**, all).
`DIAGNOSTICS TRIGGERS <bits>` selects automatic capture triggers (default
**480**, watchdog/guard/replay/assertion). Trigger selection is independent of
the warning mask. Zero triggers enables manual-only capture. Warnings indicate
suspected problems: startup, deliberate timing tricks, discarded SPI reads,
and watchdog soft resets may all be valid cartridge behavior.

## Stricter-than-emulator hardware

Real boards are less forgiving than the emulator in a few ways. These API
commands make the emulator stricter, to reproduce such failures without
hardware. All are off by default and never saved. `SPI_TIMING` and
`RAM_INIT ZERO`/`RANDOM` change emulation, so they are refused during netplay
and switched off when a netplay session starts, and a recording made with
them on replays only with the same settings.

- `SPI_TIMING MARGIN <n> [JITTER <j>] [SEED <s>]` makes every SPI transfer
  complete `n` cycles late (0–1024), plus 0–`j` pseudo-random cycles (0–255)
  from seed `s`. Code that reads SPDR at exactly 17 cycles then reads stale
  data, like a board that needs 2–4 extra cycles. `SPI_TIMING` reports the
  settings and `delayed_transfers`; `SPI_TIMING OFF` restores exact timing.
- `RAM_INIT RANDOM [SEED <s>]` fills SRAM with pseudo-random bytes at each
  reset, as real SRAM powers up, which exposes code that relies on RAM
  starting at zero. Without a seed each reset draws a fresh one and
  `RAM_INIT` reports it as `last_seed`, so a failing run can be repeated.
  `RAM_INIT ZERO` clears SRAM at each reset. `RAM_INIT KEEP` (the default)
  keeps the contents across resets, as before.
- `EMU_SET mouse_strict <0|1>` (default `0`, diagnostic-only): when enabled,
  Hyperkin SNES mouse timing violations (`mouse_timing_violation`) also inject
  shift-register bit-slip into the active mouse packet, reproducing real ghost
  clicks and jumps.
- `EMU_SET esp_net_rtt_ms <ms>` (default `0`, idealized instant localhost/LAN
  packet delivery; also `CUZEBOX_ESP_NET_RTT_MS`): injects opt-in simulated
  Wi-Fi UDP RTT (0–2000 ms) into UMX1 RX packets to expose handshake races
  (such as `UMX_OPEN_OK` vs `SEND`) while keeping normal emulation snappy.
- `RESET_INFO` reports why the CPU last started at its reset vector:
  `power_on` (load or `MCU_RESET`), `watchdog`, or `jump_to_reset_vector`
  (reached without a reset, as after a wild jump or a `jmp 0` soft reset).
  `previous_word_pc` is the word PC before it, with counts of each cause.
  Jumps are only seen while `DIAGNOSTICS` or `STACK_PROBE` is on
  (`jump_detection` says which); the other two are always recorded.

`STACK_PROBE FLOOR <addr> [BREAK]` covers stack overflow; see
[api-stack.md](api-stack.md#stack-floor).

## Failure recorder

```text
DIAGNOSTICS TRIGGERS 480
DIAGNOSTICS ARM C:/game-tests/failures
RESUME
```

ARM creates the output directory if its parent exists. The rest of the command
is the path, so spaces work without quotes. Arming clears history and takes a
checkpoint. A selected trigger freezes history and pauses at the next safe
boundary (after the instruction for CPU events). It writes one new
`failure-<time>-<serial>` directory, then disarms. Existing bundles are never
overwritten. `DIAGNOSTICS TRIGGER <numeric-id>` manually captures while armed,
regardless of trigger mask. `DISARM` frees checkpoints.

The bounded history retains:

- 1,024 event groups.
- 4,096 instruction starts, with PC, cycle, stack pointer, and opcode.
- 1,024 controller latch packets with cycle, port, slot, and bit count.
  Observation coexists with movie and logical-test input hooks.
- Two frame-boundary machine checkpoints; resets and state changes clear old
  timelines. SPI RAM is limited to 16 MiB while recording and each checkpoint
  to 32 MiB. A transient third snapshot can exist during replacement/export.

No per-instruction allocations or disk writes occur. The opt-in frame-boundary
snapshot copies can reduce speed. Disabled operation takes no snapshots and
writes no files; debugger builds retain small fixed trace arrays.

Each bundle includes `manifest.json` (trigger, ROM identity/path, behavior ID,
effective video/UART/bootloader/SPI-RAM settings, SD timing, sequence boundaries,
drop counts and completion status), `before.state`, `failure.state`,
`flash.bin` (64 KiB), `events.jsonl`, `execution.jsonl`, `inputs.jsonl`, and
`screen.bmp` when framebuffer capture is available.

The failure snapshot is taken after the triggering instruction; for watchdog
reset it is post-reset. The event and prior checkpoint retain pre-reset context.
The screenshot is the most recently rendered display and can precede a mid-frame
trigger. Export failures still pause/disarm and preserve partial output. Trust
a bundle only when its manifest exists and `complete` is true.

## Restore and reproducibility

Load the same ROM and pause, stop movies/logical tests, then:

```text
DIAGNOSTICS DISARM
DIAGNOSTICS RESTORE C:/game-tests/failures/failure-.../before.state
```

RESTORE checks ROM identity, behavior ID, size, checksum, and savestate structure
before changing the machine. Snapshot ABI requires a compatible build/architecture.

These are **diagnostic bundles**, not self-contained deterministic movies.
External SD backing files, live network traffic, keyboard events, logical-runner
bookkeeping, and movie cursors are not archived. Bounded history can be shorter
than the checkpoint interval; `replay_complete` is explicitly false. Keep the
original ROM/SD fixtures, ELF, `.cic` capture, and logical-test artifacts.
The existing `.cic` mechanism remains the strict same-build replay option.
Savestate payloads can contain device configuration.

## Game harness integration

```sh
python tools/run_game_test.py game-test.json --emulator ./cuzebox \
  --output results/new-run --failure-capture
```

This optional flag arms capture and requests a bundle with ID 1 after a failed
assertion. The runner also retains its existing logical trace, checkpoint,
screenshot, and assertion report. Game-specific interpretation stays in the
game's manifest.

`tools/test_diagnostics.py <emulator>` tests real AVR sequences, disabled
operation, safe stack updates, automatic triggers, bounded history, unique
directories, corrupt/wrong-ROM restore, and output failures.
