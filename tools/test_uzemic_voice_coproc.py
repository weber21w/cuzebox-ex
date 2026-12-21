#!/usr/bin/env python3
"""Two-instance end-to-end AVR test: UzeMic (UzeBus) -> Voice Coprocessor -> UDP -> Peer AVR."""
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


def alloc_port(sock_type):
    with socket.socket(socket.AF_INET, sock_type) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def build_rom(work: Path, name: str, local_port: int, remote_port: int, peer_id: int, remote_peer_id: int) -> Path:
    elf = work / f"{name}.elf"
    raw = work / f"{name}.bin"
    uze = work / f"{name}.uze"
    subprocess.run([
        "avr-gcc", "-mmcu=atmega644", "-DF_CPU=28636363UL", "-Os", "-Wall", "-Wextra",
        f"-DLOCAL_PORT={local_port}U",
        f"-DREMOTE_PORT={remote_port}U",
        f"-DPEER_ID={peer_id}U",
        f"-DREMOTE_PEER_ID={remote_peer_id}U",
        "-I" + str(ROOT),
        "-I" + str(ROOT / "third_party/uzenet/include"),
        str(ROOT / "tests/uzemic/avr_voice_phone.c"),
        "-o", str(elf),
    ], check=True)
    subprocess.run(["avr-objcopy", "-O", "binary", str(elf), str(raw)], check=True)
    data = raw.read_bytes()
    header = bytearray(512)
    header[:6] = b"UZEBOX"
    header[6] = 1
    struct.pack_into("<I", header, 8, len(data))
    struct.pack_into("<I", header, 334, zlib.crc32(data))
    uze.write_bytes(header + data)
    return uze


def main():
    exe = str(Path(sys.argv[1]).resolve()) if len(sys.argv) > 1 else str(ROOT / "cuzebox")
    with tempfile.TemporaryDirectory(prefix="cuzebox-uzenphone-") as tmp:
        work = Path(tmp)
        udp_a = alloc_port(socket.SOCK_DGRAM)
        udp_b = alloc_port(socket.SOCK_DGRAM)
        api_a = alloc_port(socket.SOCK_STREAM)
        api_b = alloc_port(socket.SOCK_STREAM)

        rom_a = build_rom(work, "phone_a", udp_a, udp_b, 0, 1)
        rom_b = build_rom(work, "phone_b", udp_b, udp_a, 1, 0)

        cfg_text = (
            'ResidentBootloader=0\n'
            'SerialRoute="1"\n'
            'EspEmulationModel="1"\n'
            'EspAtFirmwareProfile="2"\n'
            'Baud="115200"\n'
            'UartProfile="1"\n'
        )
        dir_a = work / "a"; dir_a.mkdir(); (dir_a / "config.cfg").write_text(cfg_text)
        dir_b = work / "b"; dir_b.mkdir(); (dir_b / "config.cfg").write_text(cfg_text)

        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        log_a = (dir_a / "emu.log").open("w+")
        log_b = (dir_b / "emu.log").open("w+")
        proc_a = subprocess.Popen(
            [exe, "--headless", "--unthrottled", "--api-port", str(api_a),
             "--mic-p2", "--mic-source", "sine", str(rom_a)],
            cwd=dir_a, env=env, stdout=log_a, stderr=log_a,
        )
        proc_b = subprocess.Popen(
            [exe, "--headless", "--unthrottled", "--api-port", str(api_b),
             "--mic-p2", "--mic-source", "sine", str(rom_b)],
            cwd=dir_b, env=env, stdout=log_b, stderr=log_b,
        )
        client_a = CUzeboxEXApi(port=api_a)
        client_b = CUzeboxEXApi(port=api_b)
        try:
            client_a.wait_ready(20)
            client_b.wait_ready(20)
            deadline = time.monotonic() + 25
            done_a = done_b = None
            while time.monotonic() < deadline and (done_a is None or done_b is None):
                for label, cli, done_cur in (("A", client_a, done_a), ("B", client_b, done_b)):
                    if done_cur is not None:
                        continue
                    vals = cli.command("READ_MEM SRAM 0x800 4")["values"]
                    code = vals[0]
                    if code == 0x80:
                        if label == "A":
                            done_a = vals
                        else:
                            done_b = vals
                    elif code >= 0xE0:
                        raise AssertionError(f"Phone {label} failed: code={code:#x} dbg={vals[1:]}")
                time.sleep(0.05)
            if done_a is None or done_b is None:
                raise AssertionError(f"Timeout waiting for two-instance call: A={done_a} B={done_b}")
            print(
                f"PASS: Two-instance UzeNetPhone call! "
                f"Peer A rx peak~{done_a[1]<<8} talkers=0x{done_a[2]:02X} vu={done_a[3]}/7 | "
                f"Peer B rx peak~{done_b[1]<<8} talkers=0x{done_b[2]:02X} vu={done_b[3]}/7"
            )
        except Exception:
            for lbl, lg in (("A", log_a), ("B", log_b)):
                lg.flush(); lg.seek(0)
                print(f"=== LOG {lbl} ===\n" + lg.read()[-3000:])
            raise
        finally:
            client_a.close(); client_b.close()
            proc_a.terminate(); proc_b.terminate()
            proc_a.wait(timeout=10); proc_b.wait(timeout=10)
            log_a.close(); log_b.close()


if __name__ == "__main__":
    main()
