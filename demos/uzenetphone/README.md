# UzeNetPhone Demo ROM

Standalone playable Uzebox ROM demonstrating the full **UzeMic (ATtiny85 UzeBus) + UzeNet Voice Coprocessor** pipeline with live NTSC video, 15,734 Hz `OCR2A` speaker output, and an interactive DTMF touch-tone keypad.

## Build

```sh
make
```

## Run in CUzeboxEX

Make sure CUzeboxEX is configured with **ESP Module + UZENET UART V4** (`EspAtFirmwareProfile="2"`, `SerialRoute="1"`, `EspEmulationModel="1"`, `Baud="115200"`).

### 1. Single-Window Loopback (Hear your own PC mic & DTMF tones!)
```sh
../../cuzebox --mic-p2 --mic-source host uzenetphone.uze
```
*(Or use `--mic-source sine` for a built-in 440 Hz test tone, or `--mic-wav clip.wav` for a looping speech clip.)*

### 2. Two-Window Live UDP Phone Call (PC-to-PC or Localhost!)
Launch two CUzeboxEX windows:
```sh
# Window A (press SELECT once -> PEER A 44100->44101)
../../cuzebox --mic-p2 --mic-source host --config phone_a.cfg uzenetphone.uze

# Window B (press SELECT twice -> PEER B 44101->44100)
../../cuzebox --mic-p2 --mic-source host --config phone_b.cfg uzenetphone.uze
```
Talk into your mic (or press **A** on the keypad to send live DTMF touch tones) and hear it play out of the other Uzebox's speaker!

## Controls (P1 SNES Pad)
* **D-Pad:** Move keypad cursor (`1–9`, `*`, `0`, `#`)
* **A:** Dial / play selected DTMF touch tone
* **B:** Play dial tone (350 + 440 Hz)
* **START:** Call / Hang up (`VOICE_OPEN` / `VOICE_CLOSE`)
* **SELECT:** Cycle mode (`LOOPBACK` → `PEER A 44100->44101` → `PEER B 44101->44100`)
* **Y:** Cycle codec (`ADPCM4 7.8K` → `ADPCM4 3.9K` → `PCM8 7.8K`)
* **X:** Toggle mic mute
* **L:** Toggle speakerphone echo ducking
* **Right Ctrl (host):** Push-to-Talk when PTT mode is enabled
