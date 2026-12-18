# Automation API breakpoints

This API layer exposes the existing debugger breakpoint helpers to external
test runners and development tools. It is meant for scripted debugging: set a
PC breakpoint, run the emulator, then inspect registers, memory, profiler data,
or watchpoint hits after execution stops.

Breakpoints use AVR word addresses, matching the debugger PC display and the
profiler API.

## Commands

```text
BREAK SET <ADDR>
BREAK CLEAR <ADDR|ALL>
BREAK LIST [START] [COUNT] [SOURCE]
BREAK NEXT [START]
BREAK TEMP SET <ADDR>
BREAK TEMP CLEAR
BREAK TEMP LIST
BREAK STEP [COUNT]
BREAK STEP_CLEAR
```

`BREAK SET` and `BREAK CLEAR` modify the persistent breakpoint map. Addresses
are masked to the AVR program word-address range.

`BREAK LIST` returns persistent breakpoints at or after `START`. `COUNT`
defaults to 64 and is clamped to 128 so the API response remains bounded.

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

`SOURCE_BREAK <FILE_INDEX> <LINE> TOGGLE` flips the breakpoint on the first
address of a source line; see the [command reference](api/commands.md).

`BREAK NEXT` is a compact query for UI clients that want to jump to the next
armed breakpoint.

Temporary breakpoints are separate from the persistent map. They are useful for
run-to-cursor, step-over, and step-out style tools, and the AVR core clears them
automatically when they fire.

`BREAK STEP [COUNT]` arms the existing instruction-step countdown and resumes
execution. When `COUNT` instructions have executed, the core stops with a debug
break. Use `BREAK STEP_CLEAR` to cancel a pending instruction-step request.

## Examples

```text
BREAK CLEAR ALL
BREAK SET 0x1234
RESUME
READ_REGS
```

```text
BREAK TEMP SET 0x1400
RESUME
BREAK TEMP LIST
```

```text
BREAK STEP 10
READ_REGS
```

These commands pair well with `PROFILE_TOP`, `READ_MEM`, and `WATCH HIT CLEAR`
for lightweight scripted debugging without adding new overhead to the already
fast AVR interpreter path.
