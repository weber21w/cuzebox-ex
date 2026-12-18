# HSYNC-polled UART with TCP as a passive endpoint

## Purpose

Uzebox software normally services UART from the scanline/HSYNC path. The game
therefore observes `RXC0`, `UDRE0`, `TXC0`, and `UDR0` by polling AVR registers;
it does not depend on USART receive or data-register-empty interrupts.

This revision keeps the established CUzeBox ESP8266/UART implementation intact
and removes host TCP socket work from that AVR register-access path.

## Correct separation

The implementation has two independent layers:

1. **Emulated AVR UART (`cu_uart.c` / `cu_avr.c`)**
   - interprets UBRR, U2X, frame format, RX enable, and TX enable;
   - controls when `RXC0`, `UDRE0`, and `TXC0` become visible;
   - controls when reads and writes of `UDR0` consume or launch a byte;
   - remains usable by polling code and by interrupt-enabled firmware;
   - retains the existing ESP8266 behavior unchanged.

2. **Host TCP endpoint (`cu_esp_net.c`)**
   - moves bytes between a nonblocking host socket and endpoint queues;
   - does not synthesize UART flags or UART frame timing;
   - does not run from `UCSR0A` reads, `UDR0` reads/writes, status getters, or
     diagnostic getters.

A burst arriving from TCP may fill the endpoint RX queue immediately. That does
not make the burst immediately visible to the emulated ATmega644. `cu_uart.c`
still exposes bytes according to the configured UART timing as the kernel polls
`UCSR0A` and reads `UDR0`.

## Problem removed

Before this revision, the following operations could call the TCP service loop:

- endpoint RX-ready query;
- endpoint byte read;
- endpoint byte write;
- TCP state/error query;
- diagnostics query.

The RX-ready query is reachable from `cu_esp_uzebox_status()`, which is reached
whenever the emulated program polls `UCSR0A`. With the FAST profile's 2048-cycle
poll cache interval, a 28.63636 MHz AVR clock can make that path eligible about
13,982 times per second per CUzeBox instance. Those calls performed host
`send()`/`recv()` work from the timing-critical emulation path and could produce
periodic host scheduling stalls.

All endpoint accessors are now pure queue operations. Only
`cu_esp_endpoint_host_tick()` performs host socket service.

## Host service cadence

`frame.c` services host endpoints:

- once at frame entry; and
- after every 32 completed scanlines.

At the normal Uzebox line rate this is roughly a 2 ms service interval. This is
not UART frame pacing. It only keeps the host socket and endpoint queues moving.
The UART model remains the sole mechanism limiting AVR-visible byte timing.

The ESP8266 module route is deliberately excluded from the generic host endpoint
tick and continues using its established timer/network path.

## Interrupt behavior

No new RX-complete or data-register-empty interrupt mechanism was added. The
existing TX-complete interrupt correction remains: the vector is eligible only
when both `TXC0` and `TXCIE0` are set.

Firmware that enables USART interrupts can still observe the same UART flags,
but Catacombs and the standard Uzebox kernel UART path are expected to consume
them through HSYNC polling.

## Files changed

- `cu_esp_net.c`
  - made TCP endpoint read/write/ready/state/diagnostic functions passive;
  - retained TCP diagnostics and nonblocking socket service;
  - confined socket service to `cu_esp_endpoint_host_tick()`.
- `frame.c`
  - added the bounded 32-scanline endpoint-service cadence.
- `tests/serial_link/tcp_serial_async_test.c`
  - explicitly advances the host endpoint in tests.
- `tests/serial_link/tcp_serial_source_audit.py`
  - prevents socket servicing from being reintroduced into AVR polling paths.

`cu_uart.c` and `cu_avr.c` are byte-for-byte unchanged from the ESP-preserving
revision.

## Test

Use the existing Catacombs EEPROM-trace ROM in both instances. Rebuild this
CUzeBox source for both instances, set one to LOCAL SERVER and the other to LOCAL
CLIENT, and retain the two TCP diagnostic CSV files and EEPROM dumps from the
same run if the wave remains.
