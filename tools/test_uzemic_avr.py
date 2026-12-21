#!/usr/bin/env python3
"""End-to-end ATmega644 cartridge test for CUzeboxEX UzeMic UzeBus device."""
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

from cuzebox_api import CUzeboxEXApi

ROOT = Path(__file__).resolve().parents[1]


def main():
    exe = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(ROOT / "cuzebox")
    with tempfile.TemporaryDirectory(prefix="cuzebox-uzemic-avr-") as tmp:
        work = Path(tmp)
        subprocess.run([
            "avr-gcc", "-mmcu=atmega644", "-DF_CPU=28636363UL", "-Os", "-Wall", "-Wextra",
            "-I" + str(ROOT),
            str(ROOT / "tests/uzemic/avr_mic_probe.c"),
            "-o", str(work / "mic_probe.elf"),
        ], check=True)
        subprocess.run([
            "avr-objcopy", "-O", "binary",
            str(work / "mic_probe.elf"), str(work / "mic_probe.bin"),
        ], check=True)
        data = (work / "mic_probe.bin").read_bytes()
        header = bytearray(512)
        header[:6] = b"UZEBOX"
        header[6] = 1
        struct.pack_into("<I", header, 8, len(data))
        struct.pack_into("<I", header, 334, zlib.crc32(data))
        (work / "mic_probe.uze").write_bytes(header + data)
        (work / "config.cfg").write_text("ResidentBootloader=0\n")

        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]

        with (work / "emulator.log").open("w+") as log:
            proc = subprocess.Popen(
                [
                    exe, "--headless", "--unthrottled",
                    "--api-port", str(port),
                    "--mic-p2", "--mic-source", "sine",
                    str(work / "mic_probe.uze"),
                ],
                cwd=work,
                env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
                stdout=log, stderr=log,
            )
            api = CUzeboxEXApi(port=port)
            try:
                api.wait_ready(20)
                deadline = time.monotonic() + 20
                result = None
                while time.monotonic() < deadline:
                    result = api.command("READ_MEM SRAM 0x800 4")
                    vals = result["values"]
                    code = vals[0]
                    if code == 0x80:
                        peak = vals[1] << 8
                        zcross = vals[2]
                        pcm_avail = vals[3]
                        print(f"PASS: AVR UzeMic UzeBus probe, 4-bit IMA-ADPCM 440Hz sine (peak~{peak}, zcross={zcross}), 8-bit PCM ({pcm_avail}B), and opcode coexistence!")
                        break
                    if code >= 0xE0:
                        raise AssertionError(f"AVR UzeMic probe failed: code={code:#x} dbg={vals[1:]}")
                    time.sleep(0.05)
                else:
                    raise AssertionError(f"AVR UzeMic probe timed out: last={result}")
            except Exception:
                log.flush()
                log.seek(0)
                print(log.read()[-4000:])
                raise
            finally:
                api.close()
                proc.terminate()
                proc.wait(timeout=10)


if __name__ == "__main__":
    main()
