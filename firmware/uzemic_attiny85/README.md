# UzeMic ATtiny85 Firmware

Reference firmware for an ATtiny85-based UzeBus microphone peripheral (standalone P2 dongle, UzeTap slot device, or embedded inside a P1 SNES controller).

## Pinout (8-pin DIP / SOIC)

| Pin | AVR Pin | Function | Notes |
| :---: | :--- | :--- | :--- |
| 1 | `PB5` (`/RESET`) | ISP Reset | Left intact for reprogramming |
| 2 | `PB3` (`ADC3`) | Mic Preamp Out | e.g., MAX9814 powered from a local 3.3V LDO (`MCP1700-3302`) |
| 3 | `PB4` | PTT Button | Active-low to GND (internal pull-up enabled) |
| 4 | `GND` | Ground | SNES port GND |
| 5 | `PB0` (`DI`) | SNES Latch | UzeBus Host -> Device data |
| 6 | `PB1` (`DO`) | SNES Data | UzeBus Device -> Host (Hi-Z unless selected!) |
| 7 | `PB2` (`USCK`) | SNES Clock | UzeBus clock |
| 8 | `VCC` | +5V | SNES port +5V (+ 0.1 µF decoupling cap) |

## Embedding Inside a P1 SNES Controller

A standard SNES controller's CD4021 shift register has a **push-pull** output on `Data`. If installing the ATtiny85 inside a P1 pad, insert a **1.5–2.2 kΩ series resistor** between CD4021 `Q8` and the cable `Data` wire so the ATtiny85 can cleanly overdrive `Data` during UzeBus sessions while staying Hi-Z during normal pad polling.

## Fuses (16 MHz Internal PLL)

```sh
avrdude -p t85 -c usbasp -U lfuse:w:0xf1:m -U hfuse:w:0xdf:m -U efuse:w:0xff:m
```

## Build

```sh
make
```

## Supported Codecs (`UZEMIC_CMD_CONFIG = 0xA2`)

| `CFG_BYTE` Bits | Status Flag | Format | Burst @ `7,867 Hz` | Burst @ `3,933 Hz` | Notes |
|---|---|---|---|---|---|
| `0x00` (default) | *(none)* | **4-bit IMA-ADPCM** | `66 B/fr` (`31.5 kbps`) | `33 B/fr` (`15.7 kbps`) | Zero lookahead, sample-by-sample ADC ISR, highest SNR at `3.9 kHz` |
| `UZEMIC_CFG_BRR2` (`0x40`) | `UZEMIC_FLAG_BRR2` (`0x80`) | **2-bit `BRR2-f01`** (`5 B / 16 sm`) | **`40–45 B/fr`** (`19.7 kbps`) | `20–25 B/fr` (`9.8 kbps`) | Zero-`MUL` foreground block encoder (`16`-entry `PROGMEM` LUT, `f0`/`f1`) + `PCINT0`/`USI_OVF` hardware-IRQ UzeBus; `~39%` less UzeBus time at `7.8 kHz`; whole 5-byte blocks (`<= 70 B`) |
| `UZEMIC_CFG_PCM8` (`0x04`) | `UZEMIC_FLAG_PCM8` (`0x20`) | **8-bit signed PCM** | `131 B/fr` *(capped `72 B`)* | `66 B/fr` (`31.5 kbps`) | Zero decode overhead on host |

### Footprint (`avr-gcc -mmcu=attiny85 -Os`, 16 MHz PLL)
- **Flash**: `2,982 B` / `8,192 B` (`36.4%`, zero software multiply/divide helpers)
- **SRAM**: `315 B` / `512 B` (`61.5%`, including `256 B` ring + double-buffered `2 × 16 B` BRR2 staging, leaving `197 B` stack)
- **UzeBus Latency**: `PCINT0_vect` captures Phase 1/2 start edges and `USI_OVF_vect` services each 8-bit USI byte in hardware (`~2 µs`), so foreground `BRR2-f01` block encoding in `main()` never stalls a host transaction.

The wire protocol, IMA-ADPCM4 codec, and `BRR2`/`BRR3` block codecs are shared bit-for-bit with CUzeboxEX (`cu_mic.c`), the AVR voice client (`uzenet_voice_client.h`), and the UzeNet Voice Coprocessor (`UN_VOICE_CODEC_BRR2 = 5`, `UN_VOICE_CODEC_BRR3 = 6`, `UN_VOICE_CODEC_BRR2_F01 = 7`) via `../../uzemic_protocol.h`.
