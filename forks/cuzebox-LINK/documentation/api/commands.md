# API command reference

This page is a starter command reference for the current automation API.

## General notes

- commands are intended for localhost use
- commands are request/response oriented
- waits are checked at frame boundaries rather than inside the CPU hot path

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

### `GET_STATE`

Returns high-level emulator state.

Typical fields may include:

- running or paused state
- frame count
- break/debug state

### `GET_FRAME`

Returns the current frame number.

## ROM control

### `LOAD_ROM WAIT <path>`

Loads a ROM and leaves it waiting so timing can begin from an explicit later command.

### `LOAD_ROM RUN <path>`

Loads a ROM and starts running immediately.

### `RESET`

Resets the emulator.

### `PAUSE`

Pauses execution.

### `RESUME`

Resumes execution.

### `STEP_FRAME`

Advances exactly one frame.

### `RUN_FRAMES <count>`

Runs a fixed number of frames.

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

### `READ_MEM <REGION> <ADDR> [LEN]`

Reads bytes from a memory region.

Known regions currently include:

- `SRAM`
- `IO`
- `EEPROM`
- `FLASH`
- `SPIRAM`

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

### `QUEUE_INPUT <player> <mask> <frames> [mask frames]...`

Queues a short scripted input sequence.

Useful for menus, deterministic title-screen navigation, and simple gameplay checks.

## Output and capture

### `SCREENSHOT [path]`

Captures the current screen image.

## Process control

### `QUIT`

Requests emulator shutdown.

## TODO

This page should later grow to include:

- exact request and response examples
- error responses
- symbol resolution details
- screenshot path behavior
- future breakpoint/watchpoint commands
