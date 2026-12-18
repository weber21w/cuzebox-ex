# ESP-preserving UART endpoint revision

This revision corrects the architecture used by the previous unified-UART
experiment.

## What was wrong with the previous experiment

The previous source replaced part of the established ESP8266 UART path with a
new receive shift-register / AVR UDR model and added new UART event scheduling
and RX/UDRE interrupt handling in `cu_avr.c`. That was too broad a change. It
risked changing ESP8266 behavior that was already working, and it introduced a
new byte-drop/overrun policy before the raw TCP endpoint had been isolated.

The paired EEPROM traces from that build support reverting it:

- player 1 stopped at frame `0x015A`;
- player 0 stopped at frame `0x015C`;
- both reached the full 180-poll timeout;
- player 0 saw seven malformed eight-byte packets and ended with two unread
  bytes;
- player 1 saw no malformed packets and no incoming bytes during the retained
  outage.

That asymmetry is consistent with corruption below the game's 64-byte RX ring.

## Corrected boundary

The established ESP8266 UART path is retained unchanged:

- `cu_uart.c` is identical to the pre-unified TCP-diagnostics revision;
- `cu_avr.c` is identical to that revision, including only the necessary
  `TXCIE0` interrupt gate fix;
- the enabled ESP8266 AT/timer path in `cu_esp_at.c` is unchanged;
- no `cu_uart_get_next_event_delay()` replacement scheduler is installed;
- no new RX-complete or UDR-empty interrupt implementation is installed.

TCP Serial remains an endpoint behind that UART boundary:

1. The OS socket moves bytes into and out of endpoint rings.
2. The existing UART status/read/write path determines when the ATmega644 can
   observe or transmit a byte.
3. TCP does not delay or "frame pace" bytes itself.
4. Socket servicing occurs once per emulated video frame as well as on endpoint
   reads/writes, so host I/O cannot depend solely on AVR polling frequency.

The ESP module route is deliberately excluded from the new host endpoint tick;
its established network and UART timer path remains authoritative.

## Local connection behavior

The LOCAL SERVER and LOCAL CLIENT presets again enable retry so either CUzeBox
instance can be started first. A gameplay reconnect is still rejected by the
game protocol after a link failure.

## Validation

Run:

```sh
bash tests/serial_link/run.sh
```

Expected output:

```text
tcp serial client/server echo/diagnostics/reconnect policy OK
uart 9600 8N1 timing OK: 2976 cycles/bit, 29760 cycles/frame
uart TX-complete IRQ gate OK: TXC0 requires TXCIE0
ESP-preserving TCP serial source audit OK
serial link regression tests OK
```

The test suite also verifies that the replacement unified scheduler and its new
RX/UDRE vectors are absent.
