# Audio-rate hints

Programs that write OCR2A more than once per scanline can opt into cycle-timed
DAC capture. The default stays the original one-sample-per-row audio path.

```c
#include "cuzebox_hex_hints.h" /* extras/ helper, or updated kernel uzebox.h */
EmulatorHint(EMU_HINT_AUDIO_RATE, 1); /* 15.7 kHz, original audio path */
EmulatorHint(EMU_HINT_AUDIO_RATE, 2); /* 31.4 kHz, two DAC samples per line */
EmulatorHint(EMU_HINT_AUDIO_RATE, 3); /* 47.2 kHz, three DAC samples per line */
```

The value describes actual DAC updates, not compressed network bit depth or
packet rate. Radio's native47 mixer always uses 3, including when paused or
buffering. Games switching their mixer cadence must change the hint too.
The marker works in HEX and UZE files. Unsupported emulators and hardware
execute its ordinary two-cycle RJMP, skipping eight data bytes without changing
registers, flags, interrupts or peripherals. Arguments are compile-time constants.

Command 0x86 uses the existing configuration-marker encoding:
`C004 4355 4848 (0x86 | rate<<8) ~(0x86 | rate<<8)` (little-endian words).
Invalid rates, signatures and complements are ignored. Repeating the same hint
is harmless and does not reset the sample clock or clear queued audio.

The active capture clock uses exact rational spacing of 1820 / rate CPU cycles,
including the 606/607-cycle cadence at 3. It samples the held DAC value in the
middle of each interval. Writes and frame completion advance capture; there is
no additional per-cycle event, interrupt, ordinary-instruction check or video
pixel check. Missing DAC writes hold their previous value. Vertical half-lines,
shortened video and blanking do not reduce the audio sample rate.

Source rates reported to the host are 15734, 31468 and 47202 Hz, retaining the
existing rounded scanline frequency (the physical clock is about 15734.265 Hz).
The output device remains at the user's selected 44.1/48/96 kHz. Hold/linear/cubic
resampling, U8/S16 output, latency presets, frequency scaling, DC blocking,
low-pass quality/strength, mono/stereo/wide monitoring, reverb and master volume
keep their saved values. Source changes flush old queued audio and filter history;
they do not reopen the device. Recording uses the full source sample count.
Output filters retain their selected cutoff, including when it is below the
new source bandwidth.

Reset, watchdog reset and state restoration clear the hint to 1, like the other
transient presentation hints. Reassert it from a regular callback to reacquire
after restore. Radio does this once per field; repeated calls cost two hardware
cycles per field and leave emulator sampling phase intact. The state-file and
input-movie ABI are unchanged. A transition frame can contain a shorter audio
segment; returning to the legacy path discards that transition's mixed-rate audio.

Validation:

```sh
python3 tools/test_hex_hint_helper.py
make TSYS=linux FLAG_OPENSSL=1 OBD=_obj_/audio-hints OUT=_obj_/audio-hints/cuzebox all _obj_/audio-hints/audio_rate_regression
_obj_/audio-hints/audio_rate_regression
python3 tools/test_audio_rate_emulator.py _obj_/audio-hints/cuzebox
```

The native test covers both CPU decoders, marker timing, counter wrap, held DAC
values, transitions/reset and the existing output/DSP settings. The AVR test
executes real 1820-cycle synthetic cartridges and verifies that all three
cadences preserve every DAC value through frame collection and host audio.
