# Cross-platform video capture fix

This checkpoint keeps the lossless 4:4:4 H.264 temporary video used while
recording, then produces a broadly compatible final MP4 with:

- H.264 High Profile video
- `yuv420p` pixel format
- `avc1` MP4 codec tag
- AAC-LC mono audio at 48 kHz
- 960 x 720 output at 59.94 frames per second
- fast-start MP4 metadata

Other changes:

- Windows uses `_popen()` / `_pclose()` and binary pipe mode.
- Windows output paths use `cmd.exe` double-quote rules; Linux/macOS retain
  POSIX shell quoting.
- Video and audio streams are mapped explicitly during muxing.
- The final file is checked before temporary recovery files are deleted.
- Encoder and mux failures retain their temporary files and identify the
  relevant `~temp*.err` or `~capturemux.err` log.
- The video save dialog and configured filename are normalized to MP4.

The old executable and object files were removed from this archive. Rebuild the
program so the executable contains the fix. `ffmpeg` must be available on PATH.

The lossless `~tempvid.mp4` remains `yuv444p` by design and may not open in the
Windows built-in player. It is an intermediate/recovery file, not the finished
recording.

## Reset-first recording

The DUMP VIDEO dialog includes a persistent RESET FIRST checkbox. When enabled,
starting capture (including F5) resets/reloads the current ROM before enabling
the capture stream, so the first recorded frame is post-reset. The option is
stored as `VideoDumpResetFirst` in `config.cfg`.
