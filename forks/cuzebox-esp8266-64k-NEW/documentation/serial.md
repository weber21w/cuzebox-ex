# Serial and Endpoints

This page covers the serial/UART development features that are especially relevant for device bring-up, emulator integration, and debugging.

## Goals

The serial stack is meant to support two different use cases at the same time:

- low-overhead normal emulation
- higher-visibility development and troubleshooting

That is why the design separates:

- UART behavior and timing
- serial endpoint backends
- optional trace and monitor tools

## UART profiles

The current UART emulation profile names are:

- `FAST`
- `BALANCED`
- `DEBUG`

### FAST

Use this when minimal host overhead matters most.

### BALANCED

Use this for development when you want better timing and more realistic behavior without going all the way to the heaviest debug path.

### DEBUG

Use this when you want the richest UART-oriented diagnostics.

## Endpoint types

The project now supports multiple serial-style backends.

### ESP Module

Virtual ESP8266-oriented serial behavior and AT command handling.

For the deeper module-side documentation, command families, SoftAP/LAN-overlay behavior, and ESP-specific debugging flow, see [ESP8266 Emulation](esp8266-emulation.md).

### Host Serial

Routes bytes to a host serial device.

### TCP Serial

A raw full-duplex TCP byte stream treated like a serial line.

Supported modes:

- `CLIENT`
- `SERVER`

Client mode is useful for tools such as bridges that already listen on a TCP port.
Server mode is useful when you want the emulator itself to accept a connection.

### Loopback

A development-oriented route that loops AVR TX back to AVR RX through the UART model.

Useful for:

- self-tests
- UART timing validation
- separating endpoint problems from UART-model problems

### MIDI routes

MIDI-related serial endpoints are present for development and integration work, but Windows visibility may depend on which backend/API the host application actually sees.

## Serial Trace

Serial Trace is a RAM-backed UART-facing trace tool intended for development.

Design goals:

- default off
- cheap when disabled
- log what the AVR actually experiences
- preserve transactional visibility

Typical information shown:

- UART config changes
- TX bytes
- RX bytes
- route/status flags
- cooked transaction lines

## ESP Monitor

The ESP Monitor is a development tool window intended to expose the current ESP-side state without requiring guesswork from raw serial traffic alone.

Typical information shown:

- route and UART profile
- ESP state flags
- station / SoftAP state
- TCP serial state
- per-link information

## Performance notes

A few rules keep the serial system practical on weaker hosts:

- backend polling is cached and budgeted
- trace is default off
- endpoint work is bounded per service tick
- UART-facing improvements are profile-sensitive instead of always-on

## TODO

This page should later include:

- screenshots of Serial Trace and ESP Monitor
- exact route names as shown in UI
- detailed MIDI route notes
- example workflows with UzeSynthBridge
