# Audio spectral / continuity debugger

This pass extends the opt-in audio debugger without adding a new emulator-side
capture path.

## Full audio page

`/audio` now derives the following from samples that the page has already
requested:

- Hann-windowed radix-2 FFT (256 / 512 / 1024 / 2048 sample windows).
- Dominant spectral peak with parabolic bin interpolation.
- Spectral centroid.
- Normalized-autocorrelation pitch estimate and confidence.
- DC offset as raw units and percent of full scale.
- Maximum adjacent sample step and count of very large steps.
- Longest constant-sample run.
- Source and host-output spectra (host L/R are overlaid when stereo).

The pitch result is intentionally labelled as an estimate. Chords, noise,
percussion and other non-periodic material can be ambiguous even when the FFT
has a strong dominant bin.

Large waveform steps are informational rather than automatically treated as
errors because square-wave/chiptune content can contain intentional sharp
edges.

## Native DAC cadence

When OCR2A history is armed, the browser derives sample cadence from the cycle
timestamps already stored in those events. It reports:

- median, minimum, maximum and average cycles between DAC writes,
- estimated update rate using the 28.63636 MHz Uzebox CPU clock,
- maximum jitter relative to the median,
- early/late interval counts,
- the event following the worst timing gap.

The worst gap can be selected and sent to the existing PC/beam debugger
correlation path. The compact debugger page also shows the cadence summary and
adds a per-event cycle-delta column.

## Performance model

No AVR, SPI, SD, audio callback or mixer execution code is modified by this
pass. FFT, pitch, DC, discontinuity and cadence analysis are browser-side
post-processing. The relatively heavier spectral analysis is throttled to
approximately 350 ms while the ordinary waveform display may refresh more
frequently.

Host-output data remains available only while the existing explicitly armed
scope callback is active. Exact PC/cycle/beam correlation remains available
only while the existing explicitly armed OCR2A history is active.
