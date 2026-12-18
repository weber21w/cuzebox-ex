# Poll-buffered raw UART endpoint correction

## Evidence from the latest paired EEPROM traces

The matching traces fail one gameplay frame apart:

- P1 stops at frame `0x0122` (290).
- P2 stops at frame `0x0123` (291).
- Both game loops remain alive and continue scheduling repair packets.
- Both retained outage windows report zero unread bytes in the AVR kernel RX ring.
- P2 sees four malformed packet candidates before final silence; P1 sees none.

This again rules out the 64-byte game-side UART RX ring as the cause.

The source audit also found that the automated Catacombs harness selected the
BALANCED UART profile, while an ordinary CUzeBox configuration defaults to FAST.
The previous validation therefore did not exercise the same UART path used by
the reported test.

## Corrected raw-endpoint model

ESP8266 module emulation is left on its established code path. The changes are
limited to raw endpoints: TCP Serial, host serial, MIDI, and loopback.

### Transmit side

The ATmega644 USART has a transmit data holding register plus a transmit shift
register. Raw endpoints now retain that hardware buffering even when the UI
profile is FAST:

1. An AVR write to UDR starts the shift register when it is idle.
2. UDRE reopens so HSYNC polling may place one additional byte in UDR.
3. That buffered byte begins only after the previous frame completes.
4. TXC becomes true only when both the shift register and UDR are empty.

The FAST profile may still tune ESP/module performance, but it no longer removes
hardware buffering from a raw cable endpoint.

### Raw endpoint isolation

After a byte is handed to a raw endpoint, `cu_uart_emit_tx_byte()` now returns.
Binary game packets are no longer also appended to the ESP8266 AT command input
buffer or considered for accidental AT command parsing.

### Host TCP servicing

Socket service remains separate from AVR UART register access. It now runs once
at video-frame entry. The previous extra `send()`/`recv()` calls from inside the
scanline loop were removed. TCP may fill an endpoint queue in a host-side burst;
AVR-visible delivery is still controlled by the emulated UBRR/U2X/frame timing
and the game's HSYNC polling of RXC/UDRE.

USART interrupts remain optional. They do not drive byte movement in this model.
The polling game observes the same register flags and UDR state directly.

## Validation

`tests/serial_link/run.sh` now tests the normal FAST-profile raw endpoint path,
not only BALANCED:

- 9600-baud 8N1 timing: 2,976 cycles/bit and 29,760 cycles/frame.
- UDR + shift-register transmit buffering under FAST.
- UDRE and TXC polling behavior.
- eight-byte RX ordering under an HSYNC-like polling cadence.
- raw binary bytes do not enter the ESP AT parser.
- actual nonblocking TCP client/server endpoint exchange through `cu_uart.c`.
- passive endpoint accessors do not service host sockets.
- TXC interrupt request remains gated by TXCIE.
- AddressSanitizer and UndefinedBehaviorSanitizer pass for the UART polling test.

This is source-level and Linux host-test validation. A Windows CUzeBox executable
was not built in this environment.

## Retest

Rebuild this CUzeBox source and use the new executable for both instances. Keep
the existing EEPROM-trace game build unchanged.

If a failure remains, press **FLUSH TCP LOG** in both Serial windows and retain
the two `tcp-serial-*.csv` files from that exact session. The EEPROM files show
what the AVR observed; the CSV files identify the socket state, queue depth,
service gaps, and exact Windows socket error.
