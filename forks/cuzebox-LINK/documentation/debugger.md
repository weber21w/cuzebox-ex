# Debugger

The debugger is intended to be a practical development tool, not just a stop-and-peek window.

This page summarizes the current feature direction.

## Build and runtime direction

The debugger should remain a build option, with development defaults favoring convenience and release builds able to trim it later.

Key goal:

- negligible burden when disabled or inactive
- richer features only when explicitly armed or opened

## Disassembly annotations

The disassembly view can now include value-oriented comments for many instructions.

Examples:

```asm
LDI r18,04      ; r18=04
LD r16,Y+       ; r16=[0152]=20, Y->0153
OUT UCSR0B,r16  ; UCSR0B=18
BRBC 1,target   ; taken -> target
```

These annotations are intended to make stepping and inspection faster by showing live consequences of instructions directly in the code view.

## Symbol support

The debugger now supports multiple symbol sources:

- manual text symbol files
- imported `.elf`
- imported `.map`
- cached imported symbols
- manual label overrides

The practical label precedence is:

1. manual label override
2. imported/cached symbol
3. built-in I/O name
4. raw address

## Watches and watchpoints

### Watches

Use watches to keep important SRAM or I/O values visible while stepping or paused.

### Watchpoints

Use watchpoints to break on selected reads or writes.

Current design goal:

- cheap early-out when no watchpoints are armed
- explicit monitoring only where it is needed

## Per-ROM debugger profiles

Debugger state is now intended to persist per ROM under a directory shaped like:

```text
debugger/<sanitized-rom-name>_<crc32>/
```

Typical contents include:

- debugger config
- symbol cache
- manual labels

This keeps project-specific debugging work attached to the ROM instead of treating each session as disposable.

## Navigation controls

Useful run-control features now include:

- step instruction
- step frame
- step over
- step out
- run to cursor / run to target

These are important because symbols and annotations are much more useful when navigation is fast.

## Good next additions

Likely future debugger work:

- call stack view
- interrupt viewer
- changed-register highlighting
- persistent window/layout state
- richer symbol browser
- API-controlled breakpoints/watchpoints

## TODO

Add screenshots and exact UI walkthroughs for:

- annotation view
- symbols section
- watches section
- watchpoints section
- profile section
