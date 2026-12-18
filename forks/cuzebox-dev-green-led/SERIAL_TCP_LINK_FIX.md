# TCP Serial link-cable fix

This snapshot fixes the emulator defects that prevented direct-UART link cable
games such as **Catacombs of the Damned** from synchronizing between two
CUzeBox instances. It also expands the Serial setup window and separates the
TCP mode, connection state, and error fields so they remain readable.

## Fixed defects

1. **Client asynchronous connect completion was stranded**

   TCP client connection jobs complete on CUzeBox's network worker. The finished
   socket was previously adopted only by the ESP AT-network tick. Raw TCP Serial
   bypasses that path, leaving the client in `CONNECTING` internally even after
   the server had accepted the operating-system connection.

   TCP Serial now drains and dispatches pending asynchronous events while a
   client connection is pending. The same dispatcher is shared with the normal
   ESP network tick so DNS, ping, UDP-resolution, and normal socket events retain
   their existing behavior.

2. **FAST UART timing used UBRR as a character time**

   `uart_baud_bits` contains the AVR UBRR divisor. FAST profile previously used
   that raw number as the number of cycles for a complete byte. At the game's
   9600-baud, 8N1 configuration, UBRR is 185, but the correct values are:

   - 2976 emulated cycles per bit
   - 10 bits per frame
   - 29760 emulated cycles per byte

   The old 185-cycle byte schedule was about 160.9 times too fast. FAST profile
   remains a simpler one-byte-at-a-time model, but now waits for one real UART
   frame before making the transmitter/receiver ready again.

3. **Polling-only UART incorrectly generated TX-complete interrupts**

   CUzeBox treated an asserted `TXC0` status bit as an interrupt request without
   checking the AVR's `TXCIE0` interrupt-enable bit. Catacombs configures a
   polling-only 9600-baud UART and intentionally leaves every UART interrupt
   disabled. Once TX/RX were enabled, the idle transmitter reported `TXC0` and
   CUzeBox repeatedly entered the USART TX vector anyway.

   This was the direct cause of the black screen and the displayed speed rising
   to roughly 30 MHz: the false interrupt corrupted the game state and prevented
   the normal 262-row video frame from completing. TX-complete interrupts now
   require both `TXC0` and `TXCIE0`, matching AVR behavior.

4. **TCP Serial setup window was too narrow**

   The Serial child window is now 620 by 420 pixels. TCP mode, status, and last
   error are displayed in separate fields, and long local-pair instructions are
   split across lines rather than being clipped.

## Validation

Run on Linux or WSL with GCC:

```sh
./tests/serial_link/run.sh
```

The tests compile the real `cu_esp_net.c` and `cu_uart.c` implementations with
function-section garbage collection, requiring no SDL development package.
They verify:

- an actual asynchronous TCP client connection to a localhost echo server;
- byte transmission and reception through the TCP Serial ring buffers;
- 9600-baud 8N1 timing in both FAST and BALANCED UART profiles;
- TX-complete interrupt gating on `TXCIE0`;
- a two-process Catacombs handshake progressing through discovery, seed
  exchange, synchronization, level entry, and gameplay while holding 262 rows
  and 476840 cycles per frame.

The generic regression suite is:

```sh
./tests/serial_link/run.sh
```

The Catacombs end-to-end test accepts the attached build's HEX and ELF files:

```sh
./tests/serial_link/run_catacombs_pair.sh \
  /path/to/CatacombsOfTheDamned.hex \
  /path/to/CatacombsOfTheDamned.elf
```

A complete Windows CUzeBox executable still requires the normal MinGW/SDL2
build environment.
