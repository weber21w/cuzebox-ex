# cuzebox-ex Architecture Rules

## C Reference + Optimized Hardware Assembly

- **Always keep a portable C reference implementation** here in `cuzebox-ex` (and in `uzenet-main`'s portable firmware core and host unit tests / sanitizers).
- **Convert actual hardware firmware routines** (ESP8266 Xtensa LX106 and ATmega644 AVR in `uzenet-main`) to **optimized assembly** where it improves speed or flash/RAM footprint, keeping the assembly bit-exact with and verified against the C reference.
- Whenever protocol, DSP/APU, CPU core, or driver behavior changes, update the portable C reference and host/emulator tests first, then update and cross-verify the optimized hardware assembly.
