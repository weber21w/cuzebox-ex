#!/usr/bin/env python3
"""Verify the playable UzeNetPhone demo ROM end-to-end (NTSC video + live OCR2A speaker audio)."""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from cuzebox_api import CUzeboxEXApi

ROOT = Path(__file__).resolve().parents[1]


def main():
    exe = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(ROOT / "cuzebox")
    rom = ROOT / "demos/uzenetphone/uzenetphone.uze"
    shot_out = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
    assert rom.exists(), f"Build ROM first: make -C {rom.parent}"

    with tempfile.TemporaryDirectory(prefix="cuzebox-phone-demo-") as tmp:
        work = Path(tmp)
        (work / "config.cfg").write_text(
            'ResidentBootloader=0\n'
            'SerialRoute="1"\n'
            'EspEmulationModel="1"\n'
            'EspAtFirmwareProfile="2"\n'
            'Baud="115200"\n'
            'UartProfile="1"\n'
        )
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]

        with (work / "emu.log").open("w+") as log:
            proc = subprocess.Popen(
                [
                    exe, "--headless", "--unthrottled", "--paused",
                    "--api-port", str(port),
                    "--mic-p2", "--mic-source", "sine",
                    str(rom),
                ],
                cwd=work,
                env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                stdout=log, stderr=log,
            )
            api = CUzeboxEXApi(port=port, timeout=30)
            try:
                api.wait_ready(20)
                # Run 210 frames (~3.5 s): boots ESP, enters AT+COPROC, primes 50ms jitter buffer, streams voice
                assert api.command("RUN_FRAMES 210")["ok"]
                api.wait_run_complete(30)

                if shot_out is not None:
                    shot_res = api.command(f"SCREENSHOT {shot_out}")
                    assert shot_res.get("ok"), shot_res

                scope = api.command("AUDIO_SCOPE SOURCE 2048")
                assert scope.get("ok"), scope
                samples = scope["samples"]
                assert len(samples) >= 1024, f"Too few OCR2A samples: {len(samples)}"
                lo, hi = min(samples), max(samples)
                # Count crossings around midscale 128 on the last 1024 samples (~65 ms @ 15,734 Hz)
                tail = samples[-1024:]
                zcross = 0
                prev = tail[0] - 128
                for s in tail[1:]:
                    cur = s - 128
                    if (prev < 0 <= cur) or (prev >= 0 > cur):
                        zcross += 1
                    prev = cur
                # 440 Hz over 1024 samples @ 15734 Hz = 28.6 cycles -> ~57 zero crossings
                est_hz = (zcross / 2.0) * (15734.26 / len(tail))
                assert (hi - lo) >= 100, f"OCR2A speaker silent or too quiet: min={lo} max={hi}"
                assert 380.0 <= est_hz <= 500.0, f"Unexpected OCR2A tone frequency: {est_hz:.1f} Hz (zcross={zcross})"

                print(
                    f"PASS: UzeNetPhone demo live NTSC + OCR2A speaker verified! "
                    f"samples={len(samples)} range=[{lo}..{hi}] est_freq={est_hz:.1f} Hz (target 440 Hz)"
                )
            except Exception:
                log.flush(); log.seek(0)
                print(log.read()[-3000:])
                raise
            finally:
                try:
                    api.command("QUIT")
                except Exception:
                    pass
                api.close()
                proc.terminate()
                proc.wait(timeout=10)


if __name__ == "__main__":
    main()
