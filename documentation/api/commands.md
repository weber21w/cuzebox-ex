# API command reference

This page is a starter command reference for the current automation API.

## Hardware diagnostics and failure capture

`DIAGNOSTICS STATUS|ENABLE|DISABLE|CLEAR|READ <sequence>|MASK <bits>|TRIGGERS <bits>|ARM <directory>|DISARM|TRIGGER <id>|RESTORE <file>`

See [hardware diagnostics](../hardware-diagnostics.md) for masks, bundle contents,
memory bounds, restore requirements, and reproducibility limits.

## General notes

- commands are intended for localhost use
- commands are request/response oriented
- up to eight localhost API clients may be connected simultaneously
- each client has independent transport queues and pending wait state
- emulator/run-control/debugger state is intentionally shared between clients
- waits are checked at frame boundaries rather than inside the CPU hot path

The settings API exposes `system_messages` (overlay visibility),
`log_verbosity` (0=Off, 1=Errors, 2=Info, 3=Debug, 4=Trace), and `fast_flash`.
These use the same persisted preferences as the GUI. See the
[logging guide](../logging.md) for message filtering and rate limits.

`EMU_STATUS` also returns `video_dump_omit_messages` (default 1).
`EMU_SET video_dump_omit_messages 0|1` changes the saved **OMIT MESSAGES**
recording preference. With 1, video captures the game buffer before emulator
text/notices are drawn; screen messages remain governed by `system_messages`.
With 0, the recorder includes visible notices as before. Changes during a
recording apply to the next rendered frame, including replay-to-video. This
does not change video dimensions, timing, audio, or screenshot settings.

## Core utility commands

### `PING`

Basic liveness check.

### `HELP`

Returns a list or summary of commands.

## ROM and emulator state

### `GET_ROM_INFO`

Returns information about the currently loaded ROM.

Expected use:

- verify the right ROM is loaded before starting a test
- report title or CRC information

`crc32` is the CRC of the ROM as loaded. `live_flash_crc32` and
`live_boot_crc32` are computed from the emulated flash as it is now: the
first is the 60K application area (`0x0000`-`0xEFFF`), the second the 4K boot
section (`0xF000`-`0xFFFF`). They change when a bootloader or self-programming
code (`SPM`) rewrites flash, so a test can confirm that a flashing tool wrote
what it should, or that the boot section survived.

### `GET_STATE`

Returns high-level emulator state.

Typical fields include:

- running or paused state
- frame count
- bounded-run state
- API port
- current and maximum API client counts

### `GET_FRAME`

Returns the current frame number.

### `MESSAGES [SINCE_SEQ]`

Returns the last 32 system messages, numbered in order, whether or not they
were shown on screen (`shown` is 0 when messages are off, the verbosity hides
them, or a menu is open). Pass the reply's `next` back as `SINCE_SEQ` to get
only newer ones:

```
{"ok":1,"next":13,"messages":[{"seq":12,"shown":1,"text":"NETPLAY SESSION STARTED"}]}
```

The web server offers the same as `GET /api/messages?since=N`.

## ROM control

### `LOAD_ROM WAIT <path>`

Loads a ROM and leaves it waiting so timing can begin from an explicit later command.

### `LOAD_ROM RUN <path>`

Loads a ROM and starts running immediately.

### `RESET`

Resets the emulator.

### `FUSES [STATUS]`

Reports the ATmega644 fuses and lock bits: `low`, `high`, `ext`, `lock`,
`user_mask` (bit 0 low, 1 high, 2 extended, 3 lock: set by the user), `bootrst`,
`boot_start` and `reset_vector` (byte addresses), and `spm_boot_only`.

### `FUSES SET <LOW|HIGH|EXT|LOCK> <VALUE|AUTO>`

Sets a fuse byte or the lock bits (`0..255`, decimal or `0x` hex) for this run,
or returns it to automatic. The value reads back at once; a high fuse's
`BOOTSZ` applies at once and its `BOOTRST` at the next reset. A user high fuse
replaces the automatic `BOOTRST` choice at ROM loads. Replies as `FUSES`. See
[AVR hardware models](../avr-hardware-options.md#fuses-lock-bits-and-the-signature-row).

### `FUSES SPM_BOOT_ONLY <0|1>`

Lets `SPM` work only from the boot section, as on hardware, for this run.

### `PAUSE`

Pauses execution.

### `RESUME`

Resumes execution.

### `STEP_FRAME`

Advances exactly one frame.

### `RUN_FRAMES <count>`

Runs a fixed number of frames.

## SD card debugger

### `SD_STATUS`

Returns an on-demand snapshot of the current SD-card state machine and AVR SPI
transfer state. It does not arm or write a trace buffer. The `protocol` object
also derives a debugger-friendly live view of the six-byte command packet,
R1/extra-response phase, data-token wait, 512-byte payload progress, CRC16
state, write response token, and busy interval. These fields are reconstructed
from state that the emulator already maintains; querying them does not enable
SD tracing.

`timing_selection` / `timing_selection_name` identify the saved policy, including
`UZE_HINT` (4). `model` describes the effective timing after resolving the loaded
ROM's hint. `SD_PRESET UZE_HINT` selects automatic timing; `SLOW`, `NORMAL`,
`FAST`, and `CUSTOM` remain manual overrides.
HEX programs can supply a runtime SD timing hint through `EMU_HINT_SD_TIMING`;
the effective preset is reported in `model`, with the saved selection unchanged.

### `SD_TRACE STATUS`

Returns whether SD protocol tracing was compiled, whether history is armed, the
history range, current break criteria, and the most recent SD-trigger hit.

### `SD_TRACE ENABLE|DISABLE|CLEAR`

Arms/disarms the 256-entry protocol history or clears it. History is independent
of SD break criteria.

### `SD_TRACE READ [seq] [count]`

Reads protocol events. Events include command/R1 transactions, multiblock sector
boundaries, initialization failures, data CRC rejects, response-latency events,
and command aborts.

### `SD_TRACE BREAK CMD <0..63> <ON|OFF>`

Arms or disarms a command breakpoint. The stop occurs after the R1 response so
the command argument, response, resulting card state, and sector are available.
`SD_TRACE BREAK CMD_CLEAR` clears all command breakpoints.

### `SD_TRACE BREAK SECTOR <sector|OFF>`

Breaks when a data command targets the selected sector or when a CMD18
multiblock read advances into it.

### `SD_TRACE BREAK INIT <ON|OFF>`

Breaks on native-mode initialization pulse/cadence failure or an initialization
command that returns an error.

### `SD_TRACE BREAK CRC <ON|OFF>`

Breaks on command R1 CRC errors and rejected write-data CRC responses.

### `SD_TRACE BREAK LATENCY <cycles|OFF>`

Breaks when the command-to-R1 response wait exceeds the selected CPU-cycle
threshold.

### `SD_TRACE HIT [CLEAR]`

Returns the most recent SD-trigger event and optionally clears the latched hit.

### `SD_REPLAY STATUS`

Returns compile state, current record/replay mode, event count/cursor, timing
tolerance, completion-break setting, and any deterministic mismatch information.

### `SD_REPLAY RECORD|STOP|CLEAR`

Starts an explicitly armed card-visible capture, stops record/replay without
discarding the captured stream, or clears the stream. Capture records separate
`BYTE_START` and `BYTE_END` events plus CS transitions and SD resets.

### `SD_REPLAY REPLAY [tolerance_cycles]`

Restores the captured initial card state at the current CPU cycle and replays the
recording. The AVR's MOSI bytes, CS/reset ordering and relative timing must match.
`tolerance_cycles` defaults to zero; a nonzero value allows that many CPU cycles
of deterministic scheduling difference per event. During replay the captured
MISO bytes are substituted directly and VFAT is not accessed.

### `SD_REPLAY READ [start] [count]`

Returns recorded events. `BYTE_START` reports the MISO byte sampled by the AVR
and its relative start cycle; `BYTE_END` reports the MOSI byte delivered to the
card and its relative end cycle. CS/reset events carry their own relative cycle.

### `SD_REPLAY SAVE <path>` / `SD_REPLAY LOAD <path>`

Saves or loads the versioned little-endian `.sdr` capture format. Loading does
not start replay; use `SD_REPLAY REPLAY` afterward.

### `SD_REPLAY BREAK_END <ON|OFF>`

Controls whether completing the final replay event requests a debugger stop.
Mismatch errors always request a debugger stop.

## Waiting commands

### `WAIT_FRAME <target> [timeout_frames]`

Waits for an absolute frame target.

### `WAIT_MEM <region> <addr> <op> <value> [timeout_frames]`

Waits until a memory condition becomes true.

Supported operators currently include:

- `==`
- `!=`
- `<`
- `<=`
- `>`
- `>=`
- `&`

## Memory and register reads

### `READ_REGS`

Returns CPU register state.

### `GET_DEBUG_INFO`

Returns debugger-oriented state.

### `DISASM <ADDR|PC> [COUNT]`

Returns decoded AVR instructions starting at a word address, `PC`, or `.`.
`COUNT` defaults to 16 and is clamped to 64 entries. Entries include the word
address, instruction length, raw program words, and formatted debugger text.

### `STACK [COUNT]`

Returns raw bytes beginning at `SP + 1`. The default is 32 bytes and the
maximum is 128.

### `STACK_PROBE [STATUS]|ON|CLEAR|OFF`

Records the lowest stack pointer reached, with the word PC of the instruction
that produced it and the CPU cycle. `ON` or `CLEAR` restarts the record and
enables sampling, `OFF` stops sampling and keeps the result, and `STATUS` (or
no argument) reads it. Samples between a write to SPH and the following write
to SPL are left out, because SP is half-updated there. Replies hold `enabled`,
`minimum_sp`, `word_pc`, `cycle`, `instructions`, `sph_pairs` and
`raw_minimum_sp` (the minimum including the left-out samples). Debugger builds
only; costs nothing while off. See [api-stack.md](../api-stack.md).

### `STACK_PROBE FLOOR <ADDR> [BREAK]|FLOOR OFF`

Turns the probe on and counts each drop of SP below `ADDR` (0x100–0x1100),
interrupts included, raising the `stack_below_floor` diagnostics warning.
`BREAK` also pauses. Adds the `floor_*` fields to the probe reply. See
[api-stack.md](../api-stack.md#stack-floor).

### `RESET_INFO`

Why the CPU last started at its reset vector (`cause`: `power_on`,
`watchdog` or `jump_to_reset_vector`), the word PC before it
(`previous_word_pc`), the cycle, the current `reset_vector`, and `counts` per
cause. Jumps are seen only while `DIAGNOSTICS` or `STACK_PROBE` is on
(`jump_detection`). See [hardware-diagnostics.md](../hardware-diagnostics.md#stricter-than-emulator-hardware).

### `SPI_TIMING [STATUS]|MARGIN <N> [JITTER <J>] [SEED <S>]|OFF`

Every SPI transfer completes `N` cycles late (0–1024) plus 0–`J`
pseudo-random cycles (0–255) from seed `S`, like a marginal board. Replies
hold `enabled`, `margin`, `jitter`, `seed` and `delayed_transfers`. Changes
emulation: off by default, not saved, refused during netplay and turned off
when a session starts.

### `RAM_INIT [STATUS]|KEEP|ZERO|RANDOM [SEED <S>]`

SRAM contents at each reset: `keep` (the default, contents survive),
`zero`, or `random` from seed `S` (or a fresh seed per reset, reported as
`last_seed`). Changes emulation: not saved; `ZERO` and `RANDOM` are refused
during netplay and turned off when a session starts.

### `CALLSTACK [COUNT]`

Returns a best-effort call chain by scanning stack byte pairs and validating
return addresses against `CALL`, `RCALL`, and `ICALL` opcodes. The result is
heuristic and intentionally excludes unvalidated stack data.

### `RUN_STATUS`

Returns debugger run-control state, including paused/running status, frame
number, active temporary run target, last breakpoint hit, and the UI debugger
status string.

### `RUN_TO <ADDR|PC>`

Arms the debugger's temporary run-to target and resumes execution.

### `STEP_INTO` / `STEP_OVER` / `STEP_OUT`

Uses the same debugger navigation helpers as the UI. `STEP_OVER` falls back to a
single-instruction step when the current instruction is not call-like.

### `SOURCE_STEP INTO|OVER|OUT [INSTRUCTION_LIMIT]`

Requires a paused debugger and source mappings from a matching ELF. INTO runs
until the source file or line changes. OVER skips called functions and interrupt
handlers; OUT runs until returning to a mapped caller line. Unmapped assembly is
traversed. Optimized code may revisit or skip lines; inlined functions share the
current machine stack frame. The instruction limit defaults to 1,000,000 and
must be 1..1,000,000. Reaching it pauses with an explanatory `RUN_STATUS` message.
Existing breakpoints/watchpoints still interrupt stepping. PAUSE, RESUME, reset,
symbol reload, or another navigation command cancels the source step. The command
returns immediately after arming; poll `RUN_STATUS` for completion.

### `MEM_SIZE <REGION>`

Returns the current size in bytes of one memory region. This is useful for tools
that need to export the complete active SPI-RAM allocation rather than assuming
a fixed size.

### `MEM_REGIONS`

Returns the current byte sizes of SRAM, I/O, Flash, EEPROM, and SPI RAM in one
response.

### `READ_MEM <REGION> <ADDR> [LEN]`

Reads bytes from a memory region. The reply holds `addr`, `len`, `frame` (the
emulated frame counter when the bytes were read, as in `GET_STATE`) and
`values`.

Known regions currently include:

- `SRAM`
- `IO`
- `EEPROM`
- `FLASH`
- `SPIRAM`

## Video timing and logic-analyzer commands

### `VIDEO_BEAM [STATUS|ENABLE|DISABLE|READ] [START] [COUNT]`

Returns the current cycle-domain beam position and line geometry. The live row
and cycle are available even when PORTC capture is disarmed. `STATUS` reports
`built` so clients can distinguish a disarmed capture from a build made with
`FLAG_BEAM_CAPTURE=0`. `ENABLE` arms the per-cycle BBGGGRRR PORTC buffer;
`DISABLE` removes that capture work while the live position remains available.

### `BEAM_HISTORY STATUS|ENABLE|DISABLE|CLEAR|READ [SEQ] [COUNT]`

Controls the opt-in instruction-to-video map. `STATUS` reports `built`; builds
with `FLAG_BEAM_HISTORY=0` retain the rest of the timing debugger but cannot arm
this history. Each retained instruction reports its sequence number, PC,
absolute start/end AVR cycle, cycle count, and start/end raster row/cycle. The
ring retains the most recent 4096 instructions. When disabled it adds no
instruction handler call beyond the shared timing gate.

### `RASTER_BREAK STATUS|SET <ROW|ANY> <CYCLE>|EVENT <RISE|FALL> [ROW|ANY]|CLEAR|HIT_CLEAR`

`SET` arms a cycle-domain breakpoint. A hit occurs at the first AVR instruction
boundary that reaches or crosses the requested beam cycle, so a multi-cycle
instruction cannot make a raster position unbreakable. `EVENT` arms a real
emulated SYNC edge breakpoint. `RISE` and `FALL` are driven by PORTB transitions
instead of assuming nominal HSync timing. Hit status reports the actual row,
cycle, mode, and PC where execution stopped.

### `LOGIC_TRACE STATUS|ENABLE|DISABLE|CLEAR`

Controls the opt-in cycle logic analyzer. `STATUS` reports the active event
count, first sequence number, capture mask, default mask, and AVR clock rate.
The default mask deliberately excludes high-volume `PORTC` writes because the
beam capture already has one `PORTC` sample per AVR cycle.

### `LOGIC_TRACE MASK [DEFAULT|ALL|NONE|VALUE]`

Selects event classes to retain in the analyzer ring. Event capture is bounded
to the most recent 8192 events.

### `LOGIC_TRACE READ [SEQ] [COUNT]`

Returns captured events with absolute cycle, scanline/cycle, type and payload.
SPI records include TX/RX bytes, exact emulated transfer duration and
CPOL/CPHA/DORD mode; IRQ records include vector/depth; Timer1 records include
the timer value. The web debugger reconstructs SPI SCK/MOSI/MISO transitions
from this metadata and can export the capture as VCD without a temporary file.

UART TX/RX events include `wire_start_cycle`, `bit_cycles`, data bits, parity, stop bits, and error flags. The web debugger reconstructs asynchronous TXD/RXD start/data/parity/stop-bit waveforms from this metadata; no per-bit trace events are generated by the emulator.

### `SCANLINE_PROFILE STATUS|ENABLE|DISABLE|CLEAR`

Controls the opt-in scanline CPU-budget profiler.

### `SCANLINE_PROFILE ROWS [START] [COUNT]` / `ROW <ROW>`

Returns per-row line length, 1820-cycle slack/overrun, instruction counts and,
for a selected row, bounded dominant-PC cycle attribution.

## Source-level debugging

Source commands use AVR **word addresses**, matching `DISASM`, breakpoints and
the PC reported by the debugger. Source information is loaded from the ELF's
DWARF line table inside CUzeboxEX and is therefore available equally to the web
debugger and other API clients.

### `LOAD_SYMBOLS <AUTO|PATH>`

Loads debugger symbols. When the selected file is an ELF, CUzeboxEX also parses
its DWARF 2-4 `.debug_line` data. `AUTO` replaces the current ROM extension
with `.elf` and tries that sibling file. Explicit `.map` and text symbol files
continue to work but do not provide source-line mappings.

### `CLEAR_SYMBOLS`

Clears imported symbols and source-line mappings.

### `SOURCE_STATUS`

Returns the active symbol file, symbol count/status, DWARF source-file count,
source-row count and source parser status.

### `SOURCE_LIST [START] [COUNT]`

Returns source files referenced by the loaded DWARF line table, including
whether each resolved source path is currently readable.

### `SOURCE_AT <ADDR|PC>`

Maps an AVR word address to source file index, path, line, column and the mapped
address interval. Returns `mapped:0` when the address has no source row.

### `SOURCE_READ <FILE_INDEX> <START_LINE> [COUNT]`

Reads source text through the CUzeboxEX API. The web server does not bypass the
API to read source files. `COUNT` defaults to 40 and is clamped to 128 lines.

### `SOURCE_BREAK <FILE_INDEX> <LINE> [SET|CLEAR|TOGGLE]`

Resolves a source line to an executable AVR word address and sets or clears a
breakpoint. `TOGGLE` sets it when that address has no breakpoint and clears
it when it has one (the web debugger's click-to-toggle markers use this). The
response includes the actual resolved line and address, and `set` tells which
way a toggle went.

## DWARF variables and types

When an ELF contains `.debug_info`/`.debug_abbrev`, CUzeboxEX also imports the
DWARF variable/type graph. The evaluator is AVR-aware and supports the normal
`-gdwarf-2` locations emitted by AVR-GCC: absolute data addresses, register
locations, frame-base-relative locals, register-relative addresses, location
lists, pieces, and common constant/arithmetic expressions. Unsupported
expressions are reported explicitly instead of being guessed.

The imported type graph includes base types, typedef/const/volatile wrappers,
pointers, arrays, structures, unions and enumerations. Structures/unions expose
member offsets; arrays expose element counts; enumerations retain enumerator
names and values.

### `DWARF_STATUS`

Returns type/variable/global counts, the number of locals currently in scope at
the PC, and the DWARF parser status.

### `DWARF_LOCALS [PC|ADDR] [OFFSET] [COUNT]`

Returns parameters and locals in scope at the selected AVR word address, with
resolved type names, current values, and register/SRAM location information.
`PC` is the default.

### `DWARF_GLOBALS [OFFSET] [COUNT]`

Returns global variables with the same value/location information.

### `DWARF_VALUE <ID> [PC|ADDR]`

Returns one variable in detail. Structures/unions include first-level members;
arrays include first-level elements (currently capped at 64 in one response).
Optimized-out or unsupported locations remain visible with a diagnostic.

### `DWARF_WRITE <ID> <VALUE> [PC|ADDR]`

While paused, writes a scalar variable up to eight bytes when its current DWARF
location is an AVR register sequence or addressable data memory. Aggregate,
optimized-out, computed-value and unsupported locations are rejected.

### `DWARF_TYPE <TYPE_ID>`

Returns one imported type and its target type, size, array count, encoding and
structure/union/enum members. Enum entries include their constant values.

## Memory scans

### `MEMSCAN START <SLOT> <REGION> <ADDR> <LEN> [ANY|VALUE|OP VALUE]`

Starts a persistent 8-bit memory search. With `ANY`, every byte begins as a
candidate. A numeric value performs an exact initial search. `EQ`, `NE`, `LT`,
`LE`, `GT`, and `GE` may also be used with a value. Four slots are available,
and scan length is clamped to 4096 bytes.

### `MEMSCAN REFINE <SLOT> <OP> [VALUE]`

Narrows the candidate set. Relational operations compare against a supplied
byte value. `CHANGED`, `UNCHANGED`, `INCREASED`, and `DECREASED` compare against
the values recorded by the previous scan operation.

### `MEMSCAN RESULTS <SLOT> [OFFSET] [COUNT]`

Returns paged candidate addresses, their last recorded values, and their current
values. `COUNT` defaults to 32 and is clamped to 128.

### `MEMSCAN STATUS` / `MEMSCAN CLEAR <SLOT|ALL>`

Lists scan slots or clears one or all persistent searches. Memory is read only
when a scan command is issued, so inactive scans add no execution-path cost.


## Profiler

Profiler commands are available when CUzeboxEX is built with debugger support.
They use AVR word addresses, matching the debugger PC display.

### `PROFILE ON`

Enables per-PC execution and cycle counting.

### `PROFILE OFF`

Disables profiling without clearing accumulated samples.

### `PROFILE CLEAR`

Clears accumulated profile samples. `PROFILE RESET` is accepted as an alias.

### `READ_PROFILE <ADDR> [LEN]`

Reads raw profiler samples starting at AVR word address `<ADDR>`. `LEN` is
clamped to 128 entries.

### `PROFILE_TOP [COUNT] [CYCLES|HITS]`

Returns the hottest profiler entries. `COUNT` defaults to 16 and is clamped to
32. Sorting defaults to total cycles; use `HITS` to sort by execution count.

## Breakpoints

Breakpoint commands are available when CUzeboxEX is built with debugger support.
They use AVR word addresses, matching the debugger PC display and profiler API.

### `BREAK SET <ADDR>`

Sets a persistent execute breakpoint.

### `BREAK CLEAR <ADDR|ALL>`

Clears one persistent breakpoint, or all persistent breakpoints.

### `BREAK LIST [START] [COUNT] [SOURCE]`

Returns persistent breakpoints at or after `START`. `COUNT` defaults to 64 and
is clamped to 128.

With `SOURCE` (or `SRC`) as the third argument, each entry becomes an object:
`addr`, `mapped`, and for addresses inside a source row from the loaded ELF,
`file` (index as in `SOURCE_LIST`), `line`, `column`, `row_addr` (first
address of that row), `path`, and `source_breakpoint` (1 when the breakpoint
is on the first address of the row, which is where `SOURCE_BREAK` puts it).
Without it the reply lists bare addresses, as before; both replies carry
`source` (0 or 1).

```text
BREAK LIST 0 10 SOURCE
{"ok":1,"start":0,"limit":10,"source":1,"breakpoints":[{"addr":16,"mapped":0},
 {"addr":24102,"mapped":1,"file":1,"line":337,"column":0,"row_addr":24102,
  "source_breakpoint":1,"path":".../kernel/uzeboxVideoEngineCore.s"}]}
```

### `BREAK NEXT [START]`

Returns the next persistent breakpoint at or after `START`.

### `BREAK TEMP SET <ADDR>` / `BREAK TEMP CLEAR` / `BREAK TEMP LIST`

Controls the existing temporary execute breakpoint used for run-to-cursor,
step-over, and step-out style tools.

### `BREAK STEP [COUNT]`

Runs for a bounded number of AVR instructions and then stops with a debug break.
`COUNT` defaults to 1.

### `BREAK STEP_CLEAR`

Cancels a pending instruction-step countdown.

## Watchpoints

Watchpoint commands are available when CUzeboxEX is built with debugger support.
They expose the existing debugger watchpoint engine through the automation API,
without changing the efficient AVR instruction path when no watchpoints are
armed. Watchpoint regions are intentionally limited to `SRAM` and `IO`, which
are the regions the core can observe directly at access time.

### `WATCH SET <SLOT> <SRAM|IO> <R|W|RW> <START> [END]`

Arms watchpoint slot `<SLOT>` for reads, writes, or both. Slots are zero-based
and currently range from 0 to 7. `END` is optional; when omitted, the
watchpoint covers one byte.

### `WATCH VALUE <SLOT> <VALUE|OFF>`

Restricts an armed slot to accesses of one byte value (0-255): the slot then
fires only when the byte read or written equals `VALUE`. `OFF` removes the
filter. Arm the slot with `WATCH SET` or `WATCH GUARD` first; `WATCH CLEAR`
also removes the filter. `WATCH LIST` reports it as `value` (`null` when
unfiltered).

```text
WATCH SET 0 SRAM W 0x0123
WATCH VALUE 0 0x40
RESUME
WATCH HIT CLEAR
```

### `WATCH CLEAR <SLOT|ALL>`

Clears one watchpoint slot, or all watchpoints.

### `WATCH LIST`

Returns all currently armed watchpoints.

### `WATCH HIT [CLEAR]`

Returns the last watchpoint hit, including slot, region, access mode, address,
value, and AVR PC word address. Add `CLEAR` to consume the hit after reading it.

## Symbol access

### `READ_SYMBOL <name>`

Reads a symbol-backed value or address.

### `WRITE_SYMBOL <name> <value>`

Writes a symbol-backed value when the symbol resolves to writable data or I/O.

## Input control

### `SET_INPUT <PLAYER> <MASK> <FRAMES>`

Sets a controller override for a fixed number of frames.

### `CLEAR_INPUT <PLAYER>`

Clears a player override.

### `PACKET_INPUT <PORT> <PACKET> [16|32]` / `PACKET_INPUT <PORT> OFF`

Latches a raw controller packet into slot 0 of port 0 or 1, through the same
packet override that input movies use. Unlike `SET_INPUT` it can send 32-bit
packets, so a test can drive an SNES mouse as well as a pad. Bits are
active-high, in shift order (bit 0 is shifted out first); the default width
is 16 bits, and 16-bit packets must fit in 16 bits. The packet stays latched
until `PACKET_INPUT <PORT> OFF`, and it overrides `SET_INPUT`, the keyboard
and host controllers on that slot.

```text
PACKET_INPUT 0 0x0456          -> joypad1_status_lo = 0x0456
PACKET_INPUT 0 0xBEEF8001 32   -> lo = 0x8001; the kernel's mouse read stores
                                  the upper 16 bits bit-reversed (0xF77D)
PACKET_INPUT 0 OFF
```

### `QUEUE_INPUT <player> <mask> <frames> [mask frames]...`

Queues a short scripted input sequence.

Useful for menus, deterministic title-screen navigation, and simple gameplay checks.

In a netplay match these inputs are the local player's pads: they are sent to
the other player like keys and gamepads are.

## Match replays

### `MATCH_REPLAY PLAY <path>|STOP|STATUS|SAVE [0|1]`

`PLAY` watches a saved netplay match (`.cmr`, see
[../match-replay-format.md](../match-replay-format.md)), loading its game if
needed. `STATUS` gives `playing`, `frame`, `frames`, `save` and `status`, the
line the GUI shows, such as `REPLAY FINISHED (1:30)` or
`REPLAY DIFFERS FROM THE MATCH AT 0:12`. `SAVE` turns saving each match to
`replays/` on or off.

### `MATCH_REPLAY WATCH <code>|SPECTATORS [0|1]`

`WATCH` watches the public lobby match with that room code live (see
[../netplay.md](../netplay.md), "Watching matches live"); `STOP` stops. While
watching, `STATUS` also gives `spectate` (`connecting`, `waiting`,
`catching_up` or `watching`; `none` otherwise) and `room`, and `status` ends
with `THE MATCH ENDED (m:ss)`. `SPECTATORS` sets whether others may watch the
public matches hosted here (`AllowSpectators`); `STATUS` gives it as
`allow_spectators`, and `spectators`, how many watch the netplay match being
played here (both players get it from lobby servers that send it; from older
ones, only the host does).
`STATUS` also gives `result` (the netplay match's last result: 1 = player 1
won, 2 = player 2, 3 = draw, 0 = none) and `result_frame`.
`MATCH_REPLAY RESULT 1|2|3` acts as if the game gave the match result hint
now (see [../netplay.md](../netplay.md#rankings)), for testing.

```text
{"ok":1,"playing":1,"frame":2400,"frames":2512,"save":1,"spectate":"watching","room":"HZ7JSC","allow_spectators":1,"spectators":0,"status":"WATCHING HOSTA VS GUESTB LIVE"}
```

### `MATCH_REPLAY SHARE <path>|SHARED`

`SHARE` uploads a match replay to the lobby's site (`https://<lobby host>`, or
the site `NETPLAY_LOBBY LIBRARY` set) in the background, for a link that plays
it in the browser emulator; the GUI's **SHARE A REPLAY** does the same and
copies the link. It fails at once while another share is running, or in a build
without downloads. `SHARED` tells how it went: `state` is `idle`, `busy`,
`done` or `failed`, `url` the link once done, and `status` the line the GUI
shows (the site's reason when it refused the replay).

```text
{"ok":1,"state":"done","url":"https://uzenet.us/emu_lobby/?replay=k7m2p9xq4t","status":"LINK COPIED: https://uzenet.us/emu_lobby/?replay=k7m2p9xq4t"}
```

## Netplay

### `NETPLAY_STATUS`

Connection, lobby and session state as JSON, including `room_code` (the relay
room), `peer_name`, and the CRCs of the loaded game and the other player's
(`rom_crc`, `peer_rom_crc`). During a match, `peer_quiet_ms` is how long the
other player has been silent (0 until 1.5 s), and `rejoin_wait_ms` is how
long the match waits for them to come back before it ends (see "The other
player's connection dropped" in [../netplay.md](../netplay.md)).

### `NETPLAY_LOBBY SERVER [HOST[:PORT]]`

Shows or sets the lobby server (saved as `NetplayLobbyServer`, default
`uzenet.us`). The reply includes this build's `version` (its `VER_NAME`) and
`netplay_version`, the release name with the compatibility key that other
players are matched by (see [../netplay.md](../netplay.md)).

```text
{"ok":1,"lobby_server":"uzenet.us","version":"v2026.12.12.1","netplay_version":"v2026.12.12.1+CDE0CED6"}
```

### `NETPLAY_LOBBY RANKINGS [ALL] [OFFSET]`

The lobby's leaderboard of the loaded game, or of all games with `ALL`, eight
players from `OFFSET` (0 = the top). Waits up to 1.5 seconds for the lobby.

```text
{"ok":1,"rom_crc":"69B24B1D","total":2,"offset":0,"status":"2 RANKED PLAYERS ON uzenet.us","players":[{"rank":1,"name":"HOSTA","played":1,"wins":1,"losses":0,"draws":1},{"rank":2,"name":"GUESTB","played":1,"wins":0,"losses":1,"draws":1}]}
```

### `NETPLAY_LOBBY LIST [ALL|WATCH]`

Lists matches waiting for a player on a compatible version, of the loaded ROM
unless `ALL` is given. `WATCH` lists instead the matches being played that can
be watched, of any game, with `watchers`, how many watch each (0 from lobby
servers that don't say). Waits up to 1.5 seconds for the lobby.

```text
{"ok":1,"total":1,"status":"1 MATCH WAITING ON uzenet.us","matches":[{"code":"HZ7JSC","host":"Player","title":"Barbarian","version":"v2026.12.12.1+CDE0CED6","note":"best of 3","rom_crc":"69B24B1D","age_s":4,"in_progress":0,"watchable":0,"watchers":0}]}
```

### `NETPLAY_LOBBY NOTE [TEXT]`

Shows or sets the note listed with the matches this emulator hosts from then
on (up to 31 printable characters; the rest of the line is the note, `-`
clears it).

```text
{"ok":1,"note":"best of 3"}
```

### `NETPLAY_LOBBY HOST [PRIVATE]` / `NETPLAY_LOBBY JOIN <CODE>`

Hosts a match of the loaded ROM (listed unless `PRIVATE`) or joins one by room
code. Both return at once; follow progress with `NETPLAY_STATUS`.

### `NETPLAY_LOBBY INVITE`

Once the hosted match has its room code, returns it and the lobby page link
that opens it, or an error when no match is open.

```text
{"ok":1,"code":"HZ7JSC","link":"https://uzenet.us/emu_lobby/?code=HZ7JSC"}
```

### `NETPLAY_LOBBY CHAT <TEXT>` / `NETPLAY_LOBBY CHATLOG [AFTER_ID]`

The lobby chat, one public channel on the lobby server that the Browse games
window and the lobby page also show. `CHAT` says the rest of the line (up to
119 printable characters) under the netplay name; `CHATLOG` only reads. Both
return up to 8 messages, oldest first: after `AFTER_ID`, or the newest ones
when it is left out or `0`. While `latest` is past the last `id` returned, ask
again from that id. Posting too fast gives `"ok":0` and a status asking to
wait. The server keeps messages in memory for up to an hour. Its own lines
announcing a new public match have `"match":1` and the room `code` to join;
requests for a game have `"wanted":1`. A name another player used in the lobby
in the last hour, or a word the server blocks, gives `"ok":0` with the reason
in `status`.

```text
{"ok":1,"latest":13,"status":"","messages":[{"id":12,"age_s":5,"name":"Player","text":"anyone up for a match?"},{"id":13,"age_s":0,"name":"Lee","text":"is hosting Barbarian - best of 3 - room HZ7JSC","match":1,"code":"HZ7JSC"}]}
```

### `NETPLAY_LOBBY ASK [TITLE]`

Looking for a match: posts a request for a game, the loaded one unless
`TITLE` is given, which the server shows as "<name> wants to play <title>".
At most once a minute; replies as `CHAT` does.

### `NETPLAY_LOBBY QUICK [CODE]` / `NETPLAY_LOBBY QUICK_STATUS` / `NETPLAY_LOBBY REMATCH`

Quick match: joins a match waiting on a compatible CUEX version, any game (or
the match with room `CODE`): one of the loaded game; else one of a game with a
copy here (a `.uze` in the ROM folder or its `uzenet-library` folder with the
host's CRC); else the oldest whose game the game library has in the host's
build (see `LIBRARY`), downloaded to `<rom folder>/uzenet-library/` and
checked against the library's size and SHA-256. The game is loaded and its CRC
checked against the host's before joining. When nobody is waiting, or no
waiting game can be had, and a game is loaded (and no `CODE` was given), it
hosts that game, listed, for the next player. With no game loaded it joins the
oldest waiting match and plays the host's copy, which the host sends over the
match connection (`status` says `PLAYING <HOST>'S COPY OF <TITLE>`); the copy is
kept in memory only. Returns at once; while `state` is `busy` (finding or
getting the game), ask `QUICK_STATUS` again. `state` is `idle`, `busy`,
`joined`, `hosting`, `failed` or `rematch`; `status` says what happened or what
to do; `code` is the room and `rom` the game file used.

After a match through the relay ends, `can_rematch` is 1, with `opponent` and
why it `ended`. `REMATCH` plays that opponent again in the same room: the host
reopens it unlisted, the guest tries to join it for a minute; either may ask
first. `state` is `rematch` until the other player is back.

```text
{"ok":1,"can_rematch":0,"opponent":"THE OTHER PLAYER","ended":"","state":"joined","status":"JOINING Lee'S Barbarian - ROOM HZ7JSC","code":"HZ7JSC","rom":"roms/uzenet-library/BARBARIN.UZE"}
```

### `NETPLAY_LOBBY LIBRARY [URL|-]`

The game library quick match and **GET GAME & JOIN** use: the website of the
lobby server (`https://<lobby host>`) unless `URL` is set; `-` goes back to
that. It is the site's `/api/roms` list (with each game's `rom_crc`, on sites
that send it) and downloads, which work for anyone while the site's public
game downloads setting is on. Only `https://` addresses are accepted, and
transfers stay on https through redirects; `http://` only to this computer
(`localhost`, `127.0.0.1`, `[::1]`), for tests. Any other address gives
`"ok":0` and changes nothing. `available` is 0 in builds without downloads
(the browser build).

```text
{"ok":1,"available":1,"library":"https://uzenet.us"}
```

### `NETPLAY_LOBBY NAME <NAME>`

Sets the netplay name, shown to the other player and in the chat.

### `GUI OPEN|CLOSE <WINDOW>` / `GUI SHOT` / `GUI SHOT_STATUS`

Opens or closes a GUI window by its title, `_` for spaces (`GUI OPEN
BROWSE_GAMES`), for tests and screenshots. `GUI SHOT` saves the next frame as
drawn to the screenshot folder, with the GUI when `SCREENSHOT_SETTINGS SET
INCLUDE_GUI 1`; `GUI SHOT_STATUS` returns `{"ok":1,"path":"..."}` once it is
saved (empty before). Needs a build with the GUI and a window: not with
`--headless` (`tools/test_netplay_lobby.py --gui-shot` runs one under
`xvfb-run`).

### `NETPLAY_LOBBY READY [0|1]` / `NETPLAY_LOBBY START` / `NETPLAY_LOBBY LEAVE`

Sets this side ready, starts the match (host, once both are ready; otherwise
`{"ok":0,"error":"cannot start yet"}`), or leaves it.
`tools/test_netplay_lobby.py` uses these to play a match between two emulators.

## Output and capture

### `SCREENSHOT [path]`

Captures the current screen image.

## Audio

There are two ways to get audio out over the API:

- `AUDIO_SCOPE` shows the most recent samples, like an oscilloscope. Use it
  for a quick look or a live view (the web debugger's Audio page uses it).
- `AUDIO_CAPTURE` records every sample from START to STOP with no gaps.
  Use it for tests, comparisons and WAV files.

Both have two streams. **Source** is what the guest wrote to the DAC
(OCR2A): unsigned 8-bit mono, 15734 Hz times the guest's audio-rate
multiplier (1, 2 or 3). **Output** is what the host plays after resampling,
filters, reverb and volume: signed 16-bit, left and right, at the output
rate (`output_rate`). A mono device gives the same value on both sides.

### `AUDIO_CAPTURE START [SOURCE|OUTPUT|BOTH] [SECONDS]`

Starts a new capture and throws away the last one. The default is `SOURCE`
and 60 seconds; `SECONDS` is 1 to 600. The memory is set aside at START and
recording stops by itself when it is full (`source_full`, `output_full` or
`frames_full` in STATUS). Nothing is recorded or allocated while no capture
is running.

Source samples are taken from each emulated frame as it ends, so pausing,
emulation speed, frame acceleration (fast flash, guest speed requests), a missing
audio device and a full playback buffer never cut or pad them. Netplay
rollback re-simulation is not recorded again; the capture holds the frames
as they were first run.

`OUTPUT` and `BOTH` arm the output scope (as `AUDIO_SCOPE ENABLE` does)
while they record, and STOP disarms it again if START armed it. With
`--headless` the output is made in step with emulation, so it lines up with
frames exactly. In a window it is pulled by the audio device in real time.
OUTPUT fails if there is no audio device and the emulator is not headless.

A typical test:

```text
PAUSE
AUDIO_CAPTURE START BOTH 30
RUN_FRAMES 600
AUDIO_CAPTURE STOP
AUDIO_CAPTURE STATS SOURCE
AUDIO_CAPTURE SAVE SOURCE /tmp/guest.wav
```

`tools/cuzebox_api.py` has `capture_audio(frames)`, `read_audio_capture(kind)`
and `read_audio_capture_frames()` for this.

### `AUDIO_CAPTURE STATUS`

`recording`, `source_armed`, `output_armed`, `seconds`; `source_count`,
`source_capacity`, `source_rate` (of the first frame), `rate_changes`,
`source_full`; `output_count` (left/right pairs), `output_capacity`,
`output_rate`, `output_channels` (always 2), `output_full`; `frame_count`,
`frame_capacity`, `frames_full`, `first_frame`, `last_frame`.

### `AUDIO_CAPTURE STOP` / `AUDIO_CAPTURE CLEAR`

STOP ends recording and keeps the samples for reading. CLEAR frees them.

### `AUDIO_CAPTURE READ <SOURCE|OUTPUT> [START] [COUNT] [DEC|HEX]`

Returns samples from index START (default 0). Page with `next` until
`count` is 0; `total` is how many there are. Most per reply:

| Stream | DEC | HEX |
| --- | --- | --- |
| SOURCE | 8192 | 16384 |
| OUTPUT | 2048 | 4096 |

COUNT 0 or more than the limit means the limit. DEC gives `samples` (source)
or `left` and `right` (output). HEX gives `data`: two hex digits per source
sample, or for output four per value (16-bit little-endian), left then right
for each frame.

### `AUDIO_CAPTURE FRAMES [START] [COUNT]`

Up to 512 rows of `[frame, source_start, source_count, output_start,
source_rate]`, one per captured frame. `frame` is the emulator's frame
counter (as in `GET_STATE`), so a test can find the samples of a given frame.
In a window, `output_start` is only where the device had got to at the time.

### `AUDIO_CAPTURE STATS <SOURCE|OUTPUT> [START] [COUNT]`

Levels over a range (default all): `count`, `silent` (every sample the
same), `min`/`max` (source) or `left_min`, `left_max`, `right_min`,
`right_max` (output), `mean_x1000` (source), RMS about the center
(`rms_centered_x1000`, or `rms_left_x1000` and `rms_right_x1000`),
`changes` and `first_change` (sample index of the first change, -1 if none;
left side for output), and `rail_low` / `rail_high` (samples at 0 or 255,
or at -32768 or 32767).

### `AUDIO_CAPTURE SAVE <SOURCE|OUTPUT> <PATH>`

Writes the whole capture as a PCM WAV file: source as 8-bit mono at
`source_rate`, output as 16-bit stereo at `output_rate`. If the guest
changed its audio rate during the capture (`rate_changes` above 0), the
source file is written at the first rate.

### `AUDIO_SCOPE STATUS|ENABLE|DISABLE|CLEAR|SOURCE [COUNT]|OUTPUT [COUNT]`

`SOURCE [COUNT]` returns up to 8192 of the newest source samples (default
2048), and never more than the ring really holds (`available`). Totals let
a poller see whether it missed anything: `guest_total` (guest samples
queued), `silence_total` (padding queued while paused or stalled in a
window) and `dropped_total` (guest frames dropped because the playback
buffer was full). `OUTPUT [COUNT]` returns up to 2048 of the newest output
frames (default 1024) and needs `ENABLE` first. `CLEAR` resets the output
buffer and its peak and rail counters. STATUS also reports `source_count`,
`source_capacity` and the three totals.

## Process control

### `QUIT`

Requests emulator shutdown.

## TODO

This page should later grow to include:

- exact request and response examples
- error responses
- symbol resolution details
- screenshot path behavior
- richer response examples

## In-memory screenshot and cycle-domain video inspection

For automated tests, launch `cuzebox --headless --paused --api-port PORT [ROM]`.
This runtime mode keeps the full compiled API/debugger capabilities, without
opening video, audio, controller devices, MicroUI, or the embedded HTTP server.
It enables TCP API access without changing saved preferences. Execution is
paced near 60 Hz by default; `--unthrottled` opts into maximum throughput.
Paused sessions sleep while continuing to service API requests.

Headless runs never ask GitHub for a newer release. A windowed run driven over
the API (`--api-port PORT` without `--headless`) does, in the background,
unless started with `--no-update-check` (this run only). `EMU_SET
check_for_updates 0|1` changes the saved setting (off also stops this run's
check and hides a newer release already found); `EMU_STATUS` reports
`check_for_updates`, `update_check` (`off`, `checking`, `done` or `stopped`)
and `newer_release`.

Guest video pixels and source audio remain available. `AUDIO_SCOPE SOURCE`
reads recent guest samples, including while paused. `AUDIO_SCOPE ENABLE`
arms synchronous output resampling/filtering into the output scope buffer;
no speakers or callback thread are used. Disabling capture removes that DSP
cost. Output sample time follows guest execution, so pausing retains samples
and generates no extra silence. Screenshot scaling, filters, and JAMMA
transforms run on request, with the visual debug HUD omitted in headless mode.

### `SCREENSHOT_SETTINGS [STATUS|PRESET <name>|SET <key> <value>]`

Read or change persistent emulator-wide screenshot settings. No argument is
equivalent to STATUS. The native screenshot dialog and web Controls page use
these same settings. Changes affect future captures; already captured bytes
are unchanged. Use `CONFIG SAVE` to flush preferences explicitly.

SET keys: `X_WIDTH` (integer 1–2880), `Y_SCALE` (integer 1–10), `SAMPLING`
(`NEAREST`, `AREA`, `LINEAR`), `BYPASS_FILTERS` (0|1), `INCLUDE_GUI` (0|1).
Invalid commands return `ok:0` without changing scale. Presets set both axes,
leaving sampling and bypass unchanged: CYCLE=1440/5 (default), RAW=1440/1,
WIDTH320=320/1, WIDTH256=256/1, WIDTH240=240/1, WIDTH192=192/1, WIDTH160=160/1.
Axes remain editable; `preset` is derived and becomes CUSTOM for other pairs.

STATUS and successful mutations return `x_width`, `y_scale`, `sampling`,
`bypass_filters`, `include_gui`, `preset`, `x_min`, `x_max`, `y_min`, `y_max`,
`x_choices`, `sampling_choices` and `presets` (name/x_width/y_scale objects).

```text
SCREENSHOT_SETTINGS PRESET WIDTH256
SCREENSHOT_SETTINGS SET Y_SCALE 3
SCREENSHOT_SETTINGS SET SAMPLING AREA
SCREENSHOT_CAPTURE
```

This exports a 256 by source_rows*3 cycle PNG with the full 1440-cycle interval
area-averaged to 256 columns. Width does not assert the game uses a 256-pixel
mode. Scale controls apply only with bypass enabled. Filtered/GUI/BMP output
retains rendered dimensions. INCLUDE_GUI affects native GUI saves only.

### `SCREENSHOT_CAPTURE [PNG|BMP]`

Captures a game-only RGB PNG by default, entirely
in memory and associates it with the requesting API client. The response
includes byte size, width, height, format and a `capture` metadata object. No host screenshot file is
created.

With the default settings (`ScreenshotBypassFilters=1`, X=1440, Y=5), each of the 1,440 active cycle
samples is one column and each captured scanline is repeated five times.
Sampling, display filters, HUD and frame blending are excluded. Black game
rows remain intact. The current completed field window has up to 225 rows;
interlaced fields weave with nearest-neighbor 5/2 scaling to preserve aspect,
and JAMMA rotation/mirrors change the image canvas
without adding letterboxing. No emulation runs merely to capture an image.
Reset/state load clears the cached pixels until the next completed field.
With bypass disabled, PNG uses the filtered game-only image. The GUI tool's
explicit Include GUI capture does not change the default API game-only path.

The response format is `png`, or `bmp24` with explicit `BMP`. Explicit BMP
retains the historical current rendered layout, including its HUD and fitting.
Always use the returned dimensions and format. The default `SCREENSHOT` file
command also writes PNG; explicit `.bmp` filenames request the legacy export.

**For AI/image consumers:** use `capture.schema == "cuex-shot-1"` and retain
the capture response with its bytes. PNG embeds identical JSON under the tEXt
keyword `CUEX.Capture`. Web downloads expose it through the
`X-CUEX-Capture-Metadata` header. Check `path`, `source_valid`, `scale_applied`,
`sampling`, `cycle_exact_x`, actual dimensions, pre-rotation dimensions and
`jamma_flags` before mapping image points to emulated cycles. Smaller X widths
lose cycle detail; AREA/LINEAR blend RGB samples. A cleared cache is black with
`source_valid:0`, which does not mean the guest rendered black. Capture is the
latest completed field, not necessarily the current partial debugger field.
The complete field definitions, sampling formulas, interlace mapping and
orientation rules are in [Screenshot interpretation](../screenshots.md#interpreting-screenshots-in-ai-agents).

### `FRAMEBUFFER_CAPTURE`

Captures a fixed 624 by 225 24-bit BMP of the game picture alone, in memory,
for tests that compare frames. It is made from the same per-field capture
banks as `SCREENSHOT_CAPTURE`, but always at the display's own 624-pixel
cycle-to-pixel mapping, whatever `SCREENSHOT_SETTINGS` say: there is no HUD,
on-screen message, display filter, blending or JAMMA rotation in it. Rows
without a completed field (after a reset, or a program that outputs no video)
are palette color 0. Like a screenshot it is the latest completed field
(field 0 of an interlaced picture), and capturing runs no emulation.

The reply holds `size`, `width` (624), `height` (225), `format` (`bmp24`),
`kind` (`framebuffer`) and `frame`. `GET_STATE` reports the same size as
`framebuffer_width`, `framebuffer_height` and `framebuffer_format`.

The framebuffer shares the client's in-memory image buffer with
`SCREENSHOT_CAPTURE`: capturing either replaces the other.

### `FRAMEBUFFER_READ <OFFSET> [LEN]` / `FRAMEBUFFER_CLEAR`

Read (at most 4096 bytes per request) and release the captured framebuffer;
they behave as `SCREENSHOT_READ` and `SCREENSHOT_CLEAR`. The embedded web
server and `tools/cuzebox_web_debugger.py` serve it as
`/api/framebuffer.bmp` (inline, for a live `<img>`) and
`/api/framebuffer-download[?name=file.bmp]` (as an attachment).

### `SCREENSHOT_READ <OFFSET> [LEN]`

Reads bytes from that client's in-memory screenshot. `LEN` is bounded to 4096
bytes per request. This is intended for streaming a browser download without a
transient file.

### `SCREENSHOT_CLEAR`

Releases the requesting client's in-memory screenshot buffer. Disconnecting the
client also releases it automatically.

The older `SCREENSHOT [PATH]` command remains the explicit host-file screenshot
operation.

### `VIDEO_BEAM [START] [COUNT]`

The default/read form returns the live cycle-domain beam state. Debugger/API
builds derive the current cycle from the absolute AVR cycle and a line-start
timestamp updated at row-producing sync falls. This avoids an always-running
per-cycle debugger counter.

When PORTC capture is armed, the response additionally contains the executed
portion of the current line as BBGGGRRR bytes. With capture off, `pixels` is
empty and `valid_cycles` is zero, but the live `cycle`, `row_pulse`,
`line_start_abs`, sync pulse counter, 1820-cycle geometry and 299-1738 active
window remain valid. A raw cycle greater than 1820 is reported rather than
clamped so late scanlines remain visible.

## Input movies

`INPUT_MOVIE STATUS` reports `active`, `replaying`, `status`, and the saved
`recording_mode` (`compact` or `debug`). `INPUT_MOVIE MODE COMPACT|DEBUG`
selects and saves the mode for subsequent recordings. Compact is the default
losslessly compressed v2 format; Full Debug writes uncompressed v1. Both retain
all events and frame checks. Playback automatically detects either format.
`INPUT_MOVIE RECORD RESET <path>` records from reset; `RECORD HERE <path>`
embeds the current starting state. `INPUT_MOVIE PLAY <path>` validates the ROM
and restores the recorded state. `INPUT_MOVIE STOP` finishes the session.
Use `.cic` (CUzeboxEX Input Capture) for new recordings. Existing CZINPUT `.cap`
files also play without conversion. Paths may include spaces. Record/Play resume execution; playback completion
pauses automatically. See [Input movies](../input-files.md).


## Logical development tests and replay inspection

`LOGICAL` configures execution-marker input sequences and atomic SRAM/SPI RAM
observations. Commands include `CONFIG`, `CONDITION`, `INPUT`, `RANGE`, `START`,
`CONTINUE`, `STOP`, `CLEAR`, `STATUS`, `READ`, `EXPORT` and `CHECKPOINT`.
Program addresses are word addresses; `CONFIG` accepts loaded program symbols.
See [the command reference and examples](../logical-development-tests.md).

`LOGICAL CHECKPOINT SAVE|LOAD <path>` persists the logical cursor and machine state.
`LOGICAL SD LOAD|SAVE <path>` uses a private raw SD image for development tests.
These commands require paused execution; output files are never overwritten.
See [advanced game tests](../game-test-advanced.md) for bounds and compatibility.

`WATCH SET` accepts `SPIRAM` in addition to SRAM/I/O. `WATCH GUARD` uses the same
arguments and breaks on accesses outside the allowed inclusive range. `WATCH HIT`
adds cycle and raster coordinates; `WATCH LIST` includes a `guard` flag.

`INPUT_MOVIE CHECKPOINT TAKE|RESTORE <0..3>` preserves complete replay state.
`INPUT_MOVIE SEEK <frame>` restores the nearest checkpoint and replays strictly to
the requested recorded frame. `INPUT_MOVIE STATUS` includes `frame` and the
emulator's `behavior_id`. Versions 3/4 recordings add subsystem fingerprints;
versions 1/2 retain their existing playback checks. See
[the binary format](../input-movie-format.md) for compatibility details.

## TV sync display preference

`EMU_SET tv_sync_pll 0|1` controls the optional horizontal TV sync model.
`EMU_STATUS` reports `tv_sync_pll`, `tv_sync_recovery`, and `tv_sync_strength`.
`EMU_SET tv_sync_strength 0..100` scales visible skew independently of recovery
(default 100), saved as `TvSyncStrength`.
`EMU_SET tv_sync_recovery 25..800` adjusts recovery speed (default 100;
higher values recover faster), saved as `TvSyncRecovery`. The default is off; `CONFIG SAVE` persists
it as `TvSyncPll`. See [TV sync PLL](../video-filters.md#tv-sync-pll-optional)
for behavior and limitations. This presentation option does not change raw
beam captures, emulated CPU timing, or replay fingerprints.

### Interlace display settings

`EMU_SET interlace_mode 0|1|2|3` selects ROM hint, off, on, or automatic detection.
`EMU_SET interlace_presentation 0|1|2` selects ROM hint, field, or weave.
`EMU_STATUS` returns both selections and `interlace_active` (detected alternating
fields). Changes apply immediately and persist like other display preferences.
See [interlaced video](../video-filters.md#interlaced-video) for ROM hint encoding
and presentation limitations.

### Area-weighted display sampling

`EMU_STATUS` includes `area_weighted` (resolved selection) and
`area_weighted_mode` (0=UZE hint, 1=nearest, 2=area-weighted).
`EMU_SET area_weighted_mode 0|1|2` changes the persistent policy.
`EMU_SET area_weighted 0|1` forces nearest or area-weighted sampling.
Area weighting applies only to the staged render path. With the default
hint policy, header byte `0x19C` bit 2 requests area weighting. HEX defaults to nearest sampling but can
request area weighting using the .hex hint marker. Older zero-filled UZE
headers use nearest sampling.
