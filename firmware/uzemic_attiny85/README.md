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

The wire protocol and 4-bit IMA-ADPCM codec are shared directly with CUzeboxEX via `../../uzemic_protocol.h`.
