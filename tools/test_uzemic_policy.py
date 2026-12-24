#!/usr/bin/env python3
"""Verify .uze PERIPHERAL_MIC (0x80) hint, MicMode (HINT/DISABLE/ENABLE), and packrom round-trip."""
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
PERIPHERAL_MIC = 128


def build_probe_bin(work: Path) -> bytes:
    elf = work / "mic_probe.elf"
    raw = work / "mic_probe.bin"
    subprocess.run([
        "avr-gcc", "-mmcu=atmega644", "-DF_CPU=28636363UL", "-Os", "-Wall", "-Wextra",
        "-I" + str(ROOT),
        str(ROOT / "tests/uzemic/avr_mic_probe.c"),
        "-o", str(elf),
    ], check=True)
    subprocess.run(["avr-objcopy", "-O", "binary", str(elf), str(raw)], check=True)
    return raw.read_bytes()


def write_uze(path: Path, data: bytes, psupport: int = 0, pdefault: int = 0) -> None:
    header = bytearray(512)
    header[:6] = b"UZEBOX"
    header[6] = 1
    struct.pack_into("<I", header, 8, len(data))
    header[14:24] = b"MICPOLICY\0"
    struct.pack_into("<I", header, 334, zlib.crc32(data))
    header[338] = psupport & 0xFF
    header[403] = pdefault & 0xFF
    path.write_bytes(header + data)


def run_probe(exe: str, work: Path, uze_path: Path, cfg_text: str) -> tuple[int, list[int]]:
    run_dir = work / f"run_{uze_path.stem}_{time.monotonic_ns()}"
    run_dir.mkdir()
    (run_dir / "config.cfg").write_text(cfg_text)

    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]

    with (run_dir / "emu.log").open("w+") as log:
        proc = subprocess.Popen(
            [exe, "--headless", "--unthrottled", "--api-port", str(port), str(uze_path)],
            cwd=run_dir,
            env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"),
            stdout=log, stderr=log,
        )
        api = CUzeboxEXApi(port=port)
        try:
            api.wait_ready(20)
            deadline = time.monotonic() + 15
            last = [0, 0, 0, 0]
            while time.monotonic() < deadline:
                vals = api.command("READ_MEM SRAM 0x800 4")["values"]
                last = vals
                if vals[0] == 0x80 or vals[0] >= 0xE0:
                    return vals[0], vals[1:]
                time.sleep(0.03)
            raise AssertionError(f"Timed out waiting for probe result: last={last}")
        finally:
            try:
                api.command("QUIT")
            except Exception:
                pass
            api.close()
            proc.terminate()
            proc.wait(timeout=10)


def test_packrom_mic(work: Path, raw_bin: bytes) -> None:
    packrom = work / "packrom_bin"
    subprocess.run(["g++", "-O2", str(ROOT / "tools/packrom/packrom.cpp"), "-o", str(packrom)], check=True)
    hex_path = work / "sample.hex"
    # Minimal Intel HEX for a 4-byte program
    hex_path.write_text(":04000000FFCF00002C\n:00000001FF\n")
    props = work / "gameinfo.properties"
    props.write_text("name=MicTest\nmic=default\nuzelink=supported\n")
    uze_out = work / "packed.uze"
    subprocess.run([str(packrom), str(hex_path), str(uze_out), str(props)], check=True,
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    hdr = uze_out.read_bytes()[:512]
    assert (hdr[0x152] & PERIPHERAL_MIC) == PERIPHERAL_MIC, f"psupport missing PERIPHERAL_MIC: {hdr[0x152]:#x}"
    assert (hdr[0x193] & PERIPHERAL_MIC) == PERIPHERAL_MIC, f"pdefault missing PERIPHERAL_MIC: {hdr[0x193]:#x}"
    assert (hdr[0x19B] & 0x01) == 0x01, f"uart missing uzelink support: {hdr[0x19B]:#x}"
    ext_hex = work / "ext.hex"
    ext_props = work / "ext.properties"
    subprocess.run([str(packrom), str(uze_out), str(ext_hex), str(ext_props)], check=True,
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    text = ext_props.read_text()
    assert "mic=supported\n" in text and "mic=default\n" in text, text
    assert "uzelink=supported\n" in text, text


def main() -> None:
    exe = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(ROOT / "cuzebox")
    with tempfile.TemporaryDirectory(prefix="cuzebox-uzemic-policy-") as tmp:
        work = Path(tmp)
        raw_bin = build_probe_bin(work)
        test_packrom_mic(work, raw_bin)

        uze_no_mic = work / "no_mic.uze"
        uze_with_mic = work / "with_mic.uze"
        write_uze(uze_no_mic, raw_bin, psupport=0, pdefault=0)
        write_uze(uze_with_mic, raw_bin, psupport=PERIPHERAL_MIC, pdefault=PERIPHERAL_MIC)

        # 1. Default MicMode=0 (.UZE HINT) + ROM without MIC bit -> probe must NOT see UzeMic (0xE2)
        code, dbg = run_probe(exe, work, uze_no_mic, "ResidentBootloader=0\nMicMode=0\nMicSource=1\n")
        assert code == 0xE2, f"Expected probe failure 0xE2 when MIC bit absent in HINT mode, got {code:#x} {dbg}"

        # 2. Default MicMode=0 (.UZE HINT) + ROM with PERIPHERAL_MIC -> auto-attaches without --mic-p2!
        code, dbg = run_probe(exe, work, uze_with_mic, "ResidentBootloader=0\nMicMode=0\nMicSource=1\n")
        assert code == 0x80, f"Expected probe PASS 0x80 when PERIPHERAL_MIC set in HINT mode, got {code:#x} {dbg}"

        # 3. MicMode=1 (DISABLE) + ROM with PERIPHERAL_MIC -> must stay disabled (0xE2)
        code, dbg = run_probe(exe, work, uze_with_mic, "ResidentBootloader=0\nMicMode=1\nMicSource=1\n")
        assert code == 0xE2, f"Expected probe failure 0xE2 in DISABLE mode, got {code:#x} {dbg}"

        # 4. MicMode=2 (ENABLE) + ROM without PERIPHERAL_MIC -> attaches unconditionally (0x80)
        code, dbg = run_probe(exe, work, uze_no_mic, "ResidentBootloader=0\nMicMode=2\nMicSource=1\n")
        assert code == 0x80, f"Expected probe PASS 0x80 in ENABLE mode, got {code:#x} {dbg}"

        print("PASS: packrom PERIPHERAL_MIC round-trip + MicMode (.UZE HINT / DISABLE / ENABLE) verified!")


if __name__ == "__main__":
    main()
