#!/usr/bin/env python3
"""Verify ultra-lightweight AVR voice client modes:
  1. Asymmetric ADPCM4 UL + PCM8 DL @ 3.9 kHz (zero AVR ADPCM decoder), RX_AUTO, TX_VAD, DUCK_GAME
  2. UN_VOICE_CFG_DIRECT_PCM + PCM8_U8 paced raw-byte downlink (1-byte AVR RAM)
  3. Simultaneous PA7 UzeNet v4 session (0x7E) + Voice Coprocessor (0xA6) coexistence
"""
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile

from cuzebox_api import CUzeboxEXApi

ROOT = Path(__file__).resolve().parents[1]


def build_rom(work: Path) -> Path:
    avr_gcc = shutil.which("avr-gcc")
    avr_objcopy = shutil.which("avr-objcopy")
    assert avr_gcc and avr_objcopy, "avr-gcc and avr-objcopy are required"
    elf = work / "avr_voice_lite.elf"
    hex_path = work / "avr_voice_lite.hex"
    subprocess.run(
        [
            avr_gcc, "-mmcu=atmega644", "-DF_CPU=28636363UL", "-Os",
            "-Wall", "-Wextra",
            f"-I{ROOT}", f"-I{ROOT / 'third_party/uzenet/include'}",
            str(ROOT / "tests/uzemic/avr_voice_lite.c"),
            "-o", str(elf),
        ],
        check=True,
    )
    subprocess.run([avr_objcopy, "-O", "ihex", "-R", ".eeprom", str(elf), str(hex_path)], check=True)
    return hex_path


def main():
    exe = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(ROOT / "cuzebox")
    with tempfile.TemporaryDirectory(prefix="cuzebox-voice-lite-") as tmp:
        work = Path(tmp)
        rom = build_rom(work)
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
            api = CUzeboxEXApi(port=port, timeout=45)
            try:
                api.wait_ready(20)
                status = 0
                mb = []
                for _ in range(30):
                    assert api.command("RUN_FRAMES 20")["ok"]
                    api.wait_run_complete(30)
                    mb = api.command("READ_MEM SRAM 0x0500 16")["values"]
                    status = mb[0]
                    if status in (0xAA, 0xEE):
                        break
                assert status == 0xAA, f"AVR voice_lite test failed: mailbox={mb}"
                print(
                    f"PASS: Ultra-lightweight voice modes verified! "
                    f"asym_pcm8_peak={mb[2]}/127 duck={mb[3]} local_talk={mb[8]} "
                    f"prox_radio_peak={mb[9]} tx_vad_silenced={mb[4]} "
                    f"flash_clip_peak={mb[10]} direct_pcm_swing={mb[5]} "
                    f"tail=0x{mb[6]:02X} pa7_coexist={mb[7]}"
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
