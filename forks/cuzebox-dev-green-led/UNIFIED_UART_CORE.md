# Unified cycle-accurate UART core

This revision removes endpoint-specific UART shortcuts. The AVR USART is now
one emulated peripheral; ESP8266 emulation, TCP Serial, host serial, MIDI, and
loopback are byte endpoints attached to the far side of that peripheral.

## Architecture

```text
AVR UDR/UCSR registers
        |
        v
common USART model
  - configured bit and frame timing
  - TX shift register + one-byte UDR buffer
  - RX shift register + CPU-visible UDR
  - RXC / UDRE / TXC / FE / DOR / UPE
        |
        v
endpoint byte interface
  - ESP8266 AT/input/output queues
  - TCP Serial queues
  - host serial
  - MIDI
  - loopback
```

Endpoints no longer decide when an AVR byte is complete. They only answer
whether a byte is available and accept a byte after the emulated TX frame has
finished.

## Transmit behavior

- A CPU write to `UDR0` enters the USART shift register immediately when idle.
- One additional byte can wait in the UDR transmit buffer.
- `UDRE0` reflects availability of that one-byte buffer.
- The endpoint does not receive the byte until all configured start, data,
  parity, and stop bits have elapsed.
- `TXC0` is asserted only after the final buffered frame completes.
- `TXC0` requests the USART TX interrupt only when `TXCIE0` is enabled.

At 28.63636 MHz, 9600-baud 8N1 with `UBRR0=185` consumes 29,760 emulated CPU
cycles per byte.

## Receive behavior

- A byte available at any endpoint first enters the common RX shift register.
- It reaches the CPU-visible UDR and asserts `RXC0` only after a complete frame.
- A second completed frame while UDR remains unread sets `DOR0`; the older UDR
  byte is preserved.
- ESP framing/baud mismatch behavior still applies only to the ESP endpoint.
  Raw cable endpoints use the AVR's configured UART rate without ESP-specific
  scrambling.

## Profiles

`FAST`, `BALANCED`, and `DEBUG` no longer select different AVR UART models.
They may change host-side work budgets or diagnostic detail, but USART frame
timing, buffering, and flags are identical.

## TCP Serial

TCP is intentionally only a reliable endpoint byte queue. Socket reads may
arrive in large host bursts, but those bytes are admitted to the AVR one UART
frame at a time. AVR TX bytes are placed in the TCP queue only when their
serialized frame completes.

The localhost presets use automatic retry so the server and client can be
started in either order. Reconnecting creates a new byte stream; a game should
still restart its own link handshake after a real disconnect.

## Validation

Run the core and endpoint tests:

```sh
./tests/serial_link/run.sh
./tests/serial_link/run_uart_tcp_pair.sh
```

The second test connects two independent processes through a real localhost
TCP socket and sends one eight-byte game packet per 30 Hz tick through the
same UART API used by the AVR core.

For Catacombs of the Damned:

```sh
./tests/serial_link/run_catacombs_pair.sh \
  /path/to/CatacombsOfTheDamned.hex \
  /path/to/CatacombsOfTheDamned.elf
```

This is a polling-UART game, so the regression also verifies stable 262-line,
476,840-cycle video frames while the link enters gameplay.
