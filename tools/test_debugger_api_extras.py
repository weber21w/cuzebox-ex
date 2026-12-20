#!/usr/bin/env python3
"""Exercise WATCH VALUE, STACK_PROBE, PACKET_INPUT, BREAK LIST SOURCE,
SOURCE_BREAK TOGGLE, FRAMEBUFFER_*, READ_MEM frame and GET_ROM_INFO live
flash CRCs against a private headless emulator.

Usage: test_debugger_api_extras.py <emulator> [--rom GAME.uze]

Without --rom the test runs a small built-in AVR program (below), so it needs
no toolchain or game files. With --rom it also checks that the framebuffer of
a real game is not blank, and drives joypad1_status_lo with PACKET_INPUT when
a sibling ELF names it.
"""
import argparse
import os
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

from cuzebox_api import CUzeboxEXApi
from test_debug_source import make_elf

ROOT = pathlib.Path(__file__).resolve().parent.parent

# avr-gcc -mmcu=atmega644 -nostdlib of:
#   0x00 ldi r28,0x00 / ldi r29,0x10 / out SPH,r29 / out SPL,r28   SP=0x1000
#   0x08 ldi r28,0xFF / ldi r29,0x0F / out SPH,r29 (SP torn 0x0F00) / out SPL,r28  SP=0x0FFF
#   0x10 ldi r16,0
#   0x12 loop: inc r16 / sts 0x0200,r16 / rcall sub / rjmp loop
#   0x1C sub: push r16 / push r17 / rcall sub2 / pop r17 / pop r16 / ret
#   0x28 sub2: push r18 / pop r18 / ret          deepest SP 0x0FF8 at word 0x14
FIXTURE_HEX = (
    ":10000000C0E0D0E1DEBFCDBFCFEFDFE0DEBFCDBFD0\n"
    ":1000100000E003950093000201D0FBCF0F931F93E4\n"
    ":0E00200003D01F910F9108952F932F910895F3\n"
    ":00000001FF\n"
)
FIXTURE_COUNTER = 0x0200
FIXTURE_MIN_SP = 0x0FF8
FIXTURE_MIN_PC = 0x28 // 2
FIXTURE_TORN_SP = 0x0F00


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("emulator", type=pathlib.Path)
    parser.add_argument("--rom", type=pathlib.Path)
    parser.add_argument("--save-framebuffer", type=pathlib.Path, help="write the --rom framebuffer BMP here")
    args = parser.parse_args()
    port = free_port()
    (ROOT / "_obj_").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="debugger-api-extras-", dir=ROOT / "_obj_") as temp:
        work = pathlib.Path(temp).resolve()
        (work / "config.cfg").write_text("ApiServer=0\nFrameRateLimiter=0\nResidentBootloader=0\nGuiPauseWhileOpen=0\n", encoding="utf-8")
        (work / "fixture.hex").write_text(FIXTURE_HEX, encoding="ascii")
        (work / "fixture.c").write_text("line1\nline2\nline3\nline4\nline5\n", encoding="utf-8")
        make_elf(work / "fixture.elf")  # rows: line 1 at word 8, line 5 at word 11
        env = dict(os.environ, SDL_VIDEODRIVER="invalid-headless-test", SDL_AUDIODRIVER="invalid-headless-test")
        process = subprocess.Popen([str(args.emulator.resolve()), "--headless", "--paused", "--unthrottled", "--api-port", str(port)],
                                   cwd=work, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                   creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
        api = CUzeboxEXApi(port=port, timeout=20)
        try:
            api.wait_ready(15)

            def command(text, ok=True):
                result = api.command(text)
                assert bool(result.get("ok")) == ok, (text, result)
                return result

            def run_frames(count):
                command("RUN_FRAMES %d" % count)
                api.wait_run_complete(timeout=60)

            def wait_paused():
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if command("RUN_STATUS")["paused"]:
                        return
                    time.sleep(.01)
                raise AssertionError("emulator did not pause")

            helptext = " ".join(command("HELP")["commands"])
            for name in ("WATCH VALUE", "STACK_PROBE", "PACKET_INPUT", "FRAMEBUFFER_CAPTURE", "FRAMEBUFFER_READ",
                         "FRAMEBUFFER_CLEAR", "BREAK LIST [START] [COUNT] [SOURCE]", "SET|CLEAR|TOGGLE"):
                assert name in helptext, name

            command("LOAD_ROM WAIT " + str(work / "fixture.hex"))
            flash = bytearray(b"\xff" * 65536)
            for line in FIXTURE_HEX.split():
                raw = bytes.fromhex(line[1:])
                if raw[3] == 0:
                    addr = (raw[1] << 8) | raw[2]
                    flash[addr:addr + raw[0]] = raw[4:4 + raw[0]]
            # Live CRCs must describe the flash as loaded: compare with READ_MEM.
            info = command("GET_ROM_INFO")
            boot = bytearray()
            for off in range(0xF000, 0x10000, 256):
                boot += bytes(command("READ_MEM FLASH %d 256" % off)["values"])
            assert info["live_boot_crc32"] == crc32(bytes(boot)), info
            assert info["live_flash_crc32"] == crc32(bytes(flash[:0xF000])), (info, crc32(bytes(flash[:0xF000])))

            # FUSES: Uzebox defaults, user bytes, BOOTSZ moving the boot section
            # and reset vector, SPM_BOOT_ONLY, and AUTO restoring the defaults.
            fuses = command("FUSES")
            print("FUSES:", fuses)
            auto_high = fuses["high"]
            assert (fuses["low"], fuses["ext"], fuses["lock"], fuses["user_mask"]) == (0xD7, 0xFF, 0xFF, 0), fuses
            assert auto_high & 0xFE == 0xD2 and fuses["boot_start"] == 0xF000, fuses
            assert fuses["spm_boot_only"] is False, fuses
            fuses = command("FUSES SET HIGH 0xD0")
            assert (fuses["high"], fuses["user_mask"], fuses["boot_start"], fuses["reset_vector"]) == (0xD0, 2, 0xE000, 0xE000), fuses
            assert command("FUSES SET lock 63")["lock"] == 0x3F
            command("FUSES SET HIGH 256", ok=False)
            command("FUSES SET BOGUS 1", ok=False)
            command("FUSES SPM_BOOT_ONLY 2", ok=False)
            assert command("FUSES SPM_BOOT_ONLY 1")["spm_boot_only"] is True
            command("FUSES SPM_BOOT_ONLY 0")
            command("FUSES SET HIGH AUTO")
            fuses = command("FUSES SET LOCK auto")
            assert (fuses["high"], fuses["lock"], fuses["user_mask"], fuses["boot_start"]) == (auto_high, 0xFF, 0, 0xF000), fuses

            # STACK_PROBE: lowest SP 0x0FF8 at push r18; the torn 0x0F00 between
            # the second SPH and SPL writes counts only toward raw_minimum_sp.
            assert command("STACK_PROBE")["enabled"] == 0
            probe = command("STACK_PROBE ON")
            assert probe["enabled"] == 1 and probe["instructions"] == 0 and probe["minimum_sp"] == 0x10FF
            command("MCU_RESET")
            run_frames(2)
            probe = command("STACK_PROBE")
            print("STACK_PROBE:", probe)
            assert probe["minimum_sp"] == FIXTURE_MIN_SP and probe["word_pc"] == FIXTURE_MIN_PC, probe
            assert probe["raw_minimum_sp"] == FIXTURE_TORN_SP and probe["sph_pairs"] == 2, probe
            assert probe["instructions"] > 10000, probe
            off = command("STACK_PROBE OFF")
            run_frames(1)
            assert command("STACK_PROBE STATUS")["instructions"] == off["instructions"]
            assert command("DIAGNOSTICS STATUS")["events"] == 0
            command("STACK_PROBE BOGUS", ok=False)

            # READ_MEM carries the frame counter.
            frame = command("GET_STATE")["frame"]
            assert command("READ_MEM SRAM %d 1" % FIXTURE_COUNTER)["frame"] == frame

            # WATCH VALUE: the counter is written with every byte value in turn.
            command("WATCH CLEAR ALL")
            command("WATCH SET 0 SRAM W %d" % FIXTURE_COUNTER)
            for value in (0x42, 0xC3):
                assert command("WATCH VALUE 0 %d" % value)["value"] == value
                assert command("WATCH LIST")["watchpoints"][0]["value"] == value
                command("RESUME")
                wait_paused()
                hit = command("WATCH HIT CLEAR")
                print("WATCH HIT with VALUE %#x:" % value, hit)
                assert hit["hit"] == 1 and hit["value"] == value and hit["addr"] == FIXTURE_COUNTER, hit
            command("WATCH VALUE 0 OFF")
            assert command("WATCH LIST")["watchpoints"][0]["value"] is None
            command("WATCH VALUE 0 256", ok=False)
            command("WATCH VALUE 99 1", ok=False)
            command("WATCH VALUE 0 0x10")
            command("WATCH CLEAR 0")
            assert command("WATCH LIST")["watchpoints"] == []
            command("WATCH SET 0 SRAM W %d" % FIXTURE_COUNTER)
            assert command("WATCH LIST")["watchpoints"][0]["value"] is None, "clearing a slot must drop its value filter"
            command("WATCH CLEAR ALL")

            # BREAK LIST SOURCE / SOURCE_BREAK TOGGLE against the fixture ELF.
            command("LOAD_SYMBOLS AUTO")
            command("BREAK CLEAR ALL")
            assert command("SOURCE_BREAK 0 1 TOGGLE")["set"] == 1
            command("BREAK SET 0x13")
            plain = command("BREAK LIST")
            assert plain["source"] == 0 and plain["breakpoints"] == [8, 0x13], plain
            listing = command("BREAK LIST 0 10 SOURCE")
            print("BREAK LIST SOURCE:", listing)
            first, second = listing["breakpoints"]
            assert first["addr"] == 8 and first["mapped"] == 1 and first["line"] == 1 and first["source_breakpoint"] == 1
            assert first["path"].endswith("fixture.c"), first
            assert second == {"addr": 0x13, "mapped": 0}, second
            assert command("SOURCE_BREAK 0 1 TOGGLE")["set"] == 0
            assert command("BREAK LIST 0 10 SRC")["breakpoints"] == [{"addr": 0x13, "mapped": 0}]
            command("BREAK LIST 0 10 NOPE", ok=False)
            command("SOURCE_BREAK 0 1 NOPE", ok=False)
            command("BREAK CLEAR ALL")

            # PACKET_INPUT argument handling (the fixture does not read pads).
            assert command("PACKET_INPUT 0 0x0123")["bits"] == 16
            assert command("PACKET_INPUT 1 0xBEEF8001 32")["packet"] == 0xBEEF8001
            command("PACKET_INPUT 0 0x12345", ok=False)
            command("PACKET_INPUT 0 1 24", ok=False)
            command("PACKET_INPUT 2 1", ok=False)
            assert command("PACKET_INPUT 0 OFF")["active"] == 0
            command("PACKET_INPUT 1 OFF")

            def framebuffer():
                cap = command("FRAMEBUFFER_CAPTURE")
                assert (cap["width"], cap["height"], cap["format"], cap["kind"]) == (624, 225, "bmp24", "framebuffer"), cap
                data = bytearray()
                while len(data) < cap["size"]:
                    data += bytes(command("FRAMEBUFFER_READ %d 4096" % len(data))["values"])
                command("FRAMEBUFFER_CLEAR")
                command("FRAMEBUFFER_READ 0 1", ok=False)
                assert data[:2] == b"BM" and struct.unpack_from("<IiiHH", data, 14) == (40, 624, 225, 1, 24)
                assert len(data) == 54 + 624 * 3 * 225 == cap["size"]
                return bytes(data)

            state = command("GET_STATE")
            assert (state["framebuffer_width"], state["framebuffer_height"]) == (624, 225)
            framebuffer()

            if args.rom:
                rom = args.rom.resolve()
                command("LOAD_ROM WAIT " + str(rom))
                info = command("GET_ROM_INFO")
                print("GET_ROM_INFO:", {k: info[k] for k in ("name", "crc32", "live_flash_crc32", "live_boot_crc32")})
                run_frames(120)
                image = framebuffer()
                pixels = image[54:]
                colors = {pixels[i:i + 3] for i in range(0, len(pixels), 3)}
                print("FRAMEBUFFER of %s: %d bytes, %d colors" % (rom.name, len(image), len(colors)))
                assert len(colors) > 1, "game framebuffer is blank"
                if args.save_framebuffer:
                    args.save_framebuffer.write_bytes(image)
                sym = {}
                if rom.with_suffix(".elf").exists():
                    command("LOAD_SYMBOLS AUTO")
                    sym = api.command("READ_SYMBOL joypad1_status_lo")
                if sym.get("ok"):
                    # Only games that poll the pad each frame can show the packet.
                    command("SET_INPUT 0 1 3")
                    run_frames(3)
                    polled = command("READ_MEM SRAM %d 2" % sym["addr"])["values"] == [1, 0]
                    command("CLEAR_INPUT 0")
                    if polled:
                        command("PACKET_INPUT 0 0x0456")
                        run_frames(3)
                        value = command("READ_MEM SRAM %d 2" % sym["addr"])["values"]
                        command("PACKET_INPUT 0 OFF")
                        print("PACKET_INPUT 0 0x0456 -> joypad1_status_lo", value)
                        assert value == [0x56, 0x04], value
                    else:
                        print("PACKET_INPUT game check skipped: %s does not poll joypad 1" % rom.name)
            print("debugger API extras: PASS")
            return 0
        finally:
            try:
                api.command("QUIT")
            except Exception:
                pass
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    sys.exit(main())
