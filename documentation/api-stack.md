# Automation API stack inspection

These commands expose the current AVR stack without adding instrumentation to
the emulator core.

```text
STACK [COUNT]
CALLSTACK [COUNT]
```

`STACK` returns bytes beginning at `SP + 1`, which is the first occupied stack
location on the emulated ATmega644. The default is 32 bytes and the request is
clamped to 128 bytes and the top of SRAM.

`CALLSTACK` scans pairs of bytes above the current stack pointer as AVR return
addresses. It only reports candidates whose preceding program word matches
`RCALL` or `ICALL`, or whose preceding two-word instruction matches `CALL`.
The default is 16 frames and the request is clamped to 32.

Because AVR code can store arbitrary data between return addresses, and because
interrupt return addresses are not preceded by a call instruction, `CALLSTACK`
is deliberately marked as heuristic. It is useful for normal C call chains but
is not a complete unwinder. `STACK` remains the authoritative raw view.

Each call-stack entry includes the stack address, return address, call-site
address, call type, and disassembly text for the call site.

## Example

```text
PAUSE
READ_REGS
STACK 48
CALLSTACK 12
DISASM PC 8
```

## Lowest stack pointer (`STACK_PROBE`)

```text
STACK_PROBE [STATUS]
STACK_PROBE ON
STACK_PROBE CLEAR
STACK_PROBE OFF
STACK_PROBE FLOOR <ADDR> [BREAK]
STACK_PROBE FLOOR OFF
```

`STACK_PROBE ON` (or `CLEAR`, which is the same) restarts the record and
samples SP before every instruction from then on. `STACK_PROBE` or
`STACK_PROBE STATUS` reports it; `OFF` stops sampling and keeps the result.
The probe is debugger-build only and does not reset with the ROM; issue
`STACK_PROBE CLEAR` (followed by `MCU_RESET` if the start-up code matters)
before the run you want to measure.

```json
{"ok":1,"enabled":1,"minimum_sp":4289,"word_pc":5807,"cycle":2448879,
 "instructions":33214223,"sph_pairs":1,"raw_minimum_sp":4289}
```

- `minimum_sp`: lowest SP seen (0x10FF until the stack has been used). The
  free SRAM below the stack is `minimum_sp` minus the top of the data and heap.
- `word_pc`: word address of the instruction that produced that SP (a push,
  call, interrupt entry or SP write).
- `cycle`: CPU cycle when it was seen.
- `instructions`: instructions sampled.
- `sph_pairs`: writes to SPH (`OUT` or `STS`) seen.
- `raw_minimum_sp`: lowest SP including the samples left out of
  `minimum_sp`, described below.

Code that changes SP writes SPH first and SPL second, so between the two
writes SP is half old and half new. Samples taken after an SPH write and
before the next SPL write are left out of `minimum_sp`, as are values below
0x100 (the I/O area, only seen before start-up code sets SP). `raw_minimum_sp`
keeps them, for comparison.

### Stack floor

```text
STACK_PROBE FLOOR <ADDR> [BREAK]
STACK_PROBE FLOOR OFF
```

`FLOOR` turns the probe on and watches for SP dropping below `ADDR`
(0x100–0x1100), inside interrupts too. Mode 748, for example, keeps its own
stack and palette at 0x1000–0x101F, so `STACK_PROBE FLOOR 0x1020` catches
the main stack growing into them. Each drop below the floor counts once in
`floor_hits` and raises the `stack_below_floor` diagnostics warning; with
`BREAK` the emulator also pauses at the first instruction below it. The probe
reply adds `floor`, `floor_break`, `floor_hits`, `floor_first_sp`,
`floor_first_word_pc`, `floor_first_cycle` and `floor_lowest_sp`.
`STACK_PROBE CLEAR` keeps the floor; `FLOOR OFF` removes it.

Sampling runs in `diagnostics_instruction()`, behind the `diagnostics_gate`
test the CPU loop already makes for the hardware diagnostics (`DIAG_CALL`).
With the probe, the warnings and the recorder all off, the CPU loop has no
extra work; with the probe on, each instruction pays for one call and a short
SP comparison. Non-debugger builds do not contain it.
