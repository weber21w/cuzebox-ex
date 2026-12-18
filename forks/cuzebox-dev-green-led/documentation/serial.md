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

The Serial backend window provides explicit connection controls:

- `CONNECT` or `RECONNECT` in client mode
- `START LISTENING` or `RESTART SERVER` in server mode
- `DISCONNECT` in either mode

Selecting `TCP SERIAL` activates the saved endpoint immediately for compatibility
with older configurations. The explicit action button applies any edited host,
port, mode, and reconnect settings and restarts the endpoint.

### Two CUzeBox instances on one machine

Use the same TCP port in both instances. The default local-pair port is `12001`.

1. In the first instance, select `TCP SERIAL`, open `BACKEND DETAILS`, select
   `SERVER`, and press `START LISTENING`. The status should become `LISTENING`.
2. In the second instance, select `TCP SERIAL`, open `BACKEND DETAILS`, select
   `CLIENT`, set the host to `127.0.0.1`, use the same port, and press `CONNECT`.
3. Both instances should report `CONNECTED` before starting the link-cable game.

The `LOCAL SERVER` and `LOCAL CLIENT` buttons apply these localhost defaults and
start their respective endpoints immediately.

### Link-cable timing

Raw serial routes still use the emulated AVR UART configuration. In the FAST
profile CUzeBox uses a coarse one-byte-at-a-time scheduler, but each byte now
occupies the complete configured UART frame rather than the raw UBRR divisor.
For a 9600-baud 8N1 link on the Uzebox clock this is 29760 emulated cycles per
byte. This is required by direct-UART games whose synchronization loops depend
on realistic transmit and receive readiness.

TCP client completion is also serviced directly by the TCP Serial route. It no
longer depends on the ESP AT-network timer, which is bypassed by raw serial
backends.

Polling-only UART software is also supported correctly. `TXC0` represents an
idle or completed transmitter, but it only enters the USART TX interrupt vector
when `TXCIE0` is enabled. This distinction is required by link games that poll
`UCSR0A` from a scanline service routine while leaving UART interrupts disabled.

The Serial window uses a wider 620-by-420 layout. TCP mode, connection status,
and the last socket error are displayed independently so `CONNECTED` and error
codes are not truncated.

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

## HSYNC polling and TCP endpoints

The emulated AVR UART remains responsible for `RXC0`, `UDRE0`, `TXC0`, and
`UDR0` timing. Raw TCP is only a byte endpoint behind that UART. Host socket
service runs independently of AVR register polling, so a scanline renderer may
poll the USART from HSYNC without invoking host network calls. TCP bursts may
fill the endpoint queue, but the configured UART timing still controls when the
ATmega644 can observe each byte. The ESP8266 route keeps its established UART
and network path.

## Built-in ESP8266 UART hot path

The built-in ESP8266 route uses the ATmega644 USART's transmit shift register
and one-byte UDR holding register even when the UART profile is **FAST**. FAST
only reduces host-side polling/diagnostic work; it does not change AVR-visible
USART buffering.

For the ESP route specifically:

- a byte written to `UDR0` reaches the emulated ESP only after the configured
  UART frame has completed;
- `UDRE0` reopens as soon as the shift register can accept the UDR holding
  byte, so firmware can pipeline two bytes as on the ATmega644;
- `TXC0` is not visible until the final buffered frame completes;
- the first ESP-to-AVR response byte consumes one receive frame before `RXC0`
  becomes visible; and
- the FAST profile caches expensive ESP timer/network polling. At 9600-baud
  8N1 (`UBRR0=185` at 28.63636 MHz), the host-work cadence is about 7,440 AVR
  cycles instead of 2,048, while known UART-ready deadlines bypass the cache
  and remain cycle-exact. At 115200 baud the 2,048-cycle floor is retained.

This keeps HSYNC-polled firmware inexpensive on the host while preserving the
UART timing that the AVR program can observe. `tests/serial_link/esp_uart_hotpath_test.c`
locks down these properties.
