# Slow play and normal-speed demo videos

Open **Config > Video > Emulation Speed** and select **25%, 50%, 75% or 100%**.
The setting defaults to 100% and is saved as `EmulationSpeed` in the selected
configuration file. Older configurations keep normal speed. Unsupported values
fall back to 100%; the API rejects unsupported settings.

For Joust demos, try 50% first. Use F5 / **Tools > Dump Video** to start and stop
recording. Leave **Reset First** off to record from your current position.
Alternatively record a `.cic` in **Tools > Input Files**, stop, then play that
movie with **Record Video** checked. Input replay runs at normal speed.

Two minutes of continuous play at 50% produce about one minute of footage.
Live sound is muted during slow play; exported audio retains its normal pitch
and timing. Pauses and idle host ticks do not add frames to the export. FFmpeg
must be installed and available in PATH, as for the existing video recorder.

The GUI and input loop retain normal pacing. The speed control gates complete
guest frames before input capture and AVR execution. It does not change CPU,
timer, video, game or audio clocks. F10 still advances exactly one guest frame.
Slow settings stay paced even when the normal frame limiter is switched off.
CUEX netplay, input replay, fast loading and `--headless --unthrottled` bypass
slow play without overwriting the saved preference. Use slow play for local
games; external services used by guest software still have real-world timeouts.

Web Controls offer the same selection. API:

```text
EMU_SET emulation_speed 50
EMU_STATUS
```

Status includes `emulation_speed` (preference) and `effective_emulation_speed`.

## Development and verification

Implemented in the requested checkout at `~/dev/uzebox-master/tools/CUzeboxEX/`,
starting from GitHub revision `70a80ad5dff491d4dab2b171fa5c2160883f5085`.

```sh
make -j4 FLAG_OPENSSL=1
python3 tools/test_emulation_speed.py ./cuzebox /path/to/JOUST78.UZE
make -j4 -f tests/preferences/Makefile FLAG_OPENSSL=1 video-settings-test
python3 tools/test_input_movie_api.py ./cuzebox
python3 tools/test_config_path.py ./cuzebox
```

The Joust build-142 test restores the same state for each speed and exports 60
frames. Measured wall durations were 1.008 / 1.335 / 1.992 / 3.925 seconds at
100 / 75 / 50 / 25 percent. Every MP4 has 60 frames, about 1.001 seconds of video
and audio, and mono 48 kHz audio. Decoded video hashes and decoded PCM audio
hashes match across all four clips. CPU state also matches after every run.
Slow-recorded input replays at normal speed to the same CPU state. The test
checks pause, frame advance, invalid API values and configuration save/reload.

The GUI regression checks the control's visibility, normal defaults, speed
overrides for netplay/loading/unthrottled runs, preference retention and existing
viewport/scrolling behavior. Existing input-movie and config-isolation tests pass.
Reviewable clips and JSON are under `_obj_/speed-control/`; GUI screenshots are
under `_obj_/video-settings-run/`. Source changes are local, not pushed.
