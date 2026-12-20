#!/usr/bin/env python3
"""Exercise the hardware-strictness debugging commands from issue #22 against a
private headless emulator: SPI_TIMING, the spi_interrupt_mid_transfer warning,
STACK_PROBE FLOOR, RESET_INFO and RAM_INIT.

Usage: test_hardware_strictness_api.py <emulator>

The fixtures are small AVR programs, assembled with
avr-gcc -mmcu=atmega644 -nostdlib -x assembler-with-cpp and kept here as
Intel HEX, so the test needs no toolchain.
"""
import argparse
import os
import pathlib
import socket
import subprocess
import tempfile
import time

from cuzebox_api import CUzeboxEXApi
from test_debugger_api_extras import FIXTURE_HEX as STACK_HEX

ROOT = pathlib.Path(__file__).resolve().parent.parent

# spi.S:
#   ; SPI at fosc/2 (16 cycles a byte); SPSR is sampled 21 cycles after the write
#   .org 0
#     ldi r16,0x50
#     out 0x2C,r16        ; SPCR: SPE|MSTR
#     ldi r16,0x01
#     out 0x2D,r16        ; SPSR: SPI2X
#   loop:
#     ldi r17,0xA5
#     out 0x2E,r17        ; SPDR: start
#     .rept 20
#     nop
#     .endr
#     in r18,0x2D         ; SPIF set only if the byte finished within 21 cycles
#     sts 0x0200,r18
#   wait:
#     in r18,0x2D
#     sbrs r18,7
#     rjmp wait
#     in r19,0x2E
#     lds r20,0x0201
#     inc r20
#     sts 0x0201,r20
#     rjmp loop
SPI_HEX = (
    ":1000000000E50CBD01E00DBD15EA1EBD00000000BD\n"
    ":1000100000000000000000000000000000000000E0\n"
    ":1000200000000000000000000000000000000000D0\n"
    ":10003000000000002DB5209300022DB527FFFDCF55\n"
    ":0E0040003EB540910102439540930102DDCF91\n"
    ":00000001FF\n"
)
SPI_SAMPLE = 0x0200    # SPSR 21 cycles after each SPDR write
SPI_COUNT = 0x0201

# irq.S:
#   ; Main loop keeps a slow SPI byte in flight; Timer1 COMPA fires every 400
#   ; cycles and writes SPDR when SRAM 0x0210 bit 0 is set.
#   .org 0
#     jmp start
#   .org 0x34             ; word 0x1A: TIMER1 COMPA
#     jmp isr
#   start:
#     ldi r16,0x10
#     out 0x3E,r16
#     ldi r16,0xFF
#     out 0x3D,r16        ; SP = 0x10FF
#     ldi r16,0x53
#     out 0x2C,r16        ; SPCR: SPE|MSTR|fosc/128
#     ldi r16,0x01
#     sts 0x89,r16
#     ldi r16,0x90
#     sts 0x88,r16        ; OCR1A = 400
#     ldi r16,0x09
#     sts 0x81,r16        ; TCCR1B: CTC, no prescale
#     ldi r16,0x02
#     sts 0x6F,r16        ; TIMSK1: OCIE1A
#     sei
#   main:
#     ldi r17,0x5A
#     out 0x2E,r17
#   mwait:
#     in r18,0x2D
#     sbrs r18,7
#     rjmp mwait
#     in r19,0x2E
#     rjmp main
#   isr:
#     push r16
#     in r16,0x3F
#     push r16
#     lds r16,0x0210
#     sbrc r16,0
#     out 0x2E,r16
#     lds r16,0x0211
#     inc r16
#     sts 0x0211,r16
#     pop r16
#     out 0x3F,r16
#     pop r16
#     reti
IRQ_HEX = (
    ":100000000C941C0000000000000000000000000034\n"
    ":1000100000000000000000000000000000000000E0\n"
    ":1000200000000000000000000000000000000000D0\n"
    ":10003000000000000C94360000E10EBF0FEF0DBF72\n"
    ":1000400003E50CBD01E00093890000E900938800FE\n"
    ":1000500009E00093810002E000936F0078941AE5B4\n"
    ":100060001EBD2DB527FFFDCF3EB5F9CF0F930FB7BE\n"
    ":100070000F930091100200FD0EBD00911102039537\n"
    ":0C008000009311020F910FBF0F91189513\n"
    ":00000001FF\n"
)
IRQ_FLAG = 0x0210      # bit 0: the ISR writes SPDR
IRQ_COUNT = 0x0211
IRQ_MAIN_WORDS = range(0x30, 0x36)
IRQ_ISR_WORDS = range(0x36, 0x44)

# reset.S:
#   ; Run 1 jumps to the reset vector, run 2 lets the watchdog reset the CPU,
#   ; run 3 and later idle. The run counter is SRAM 0x0300.
#   .org 0
#     lds r16,0x0300
#     inc r16
#     sts 0x0300,r16
#     cpi r16,1
#     breq first
#     cpi r16,2
#     breq second
#   idle:
#     rjmp idle
#   first:
#     jmp 0
#   second:
#     ldi r17,0x18
#     sts 0x60,r17        ; WDTCSR: WDCE|WDE
#     ldi r17,0x08
#     sts 0x60,r17        ; WDE only: system reset after ~16 ms
#   spin:
#     rjmp spin
RESET_HEX = (
    ":1000000000910003039500930003013019F00230C2\n"
    ":1000100019F0FFCF0C94000018E11093600018E075\n"
    ":0600200010936000FFCF09\n"
    ":00000001FF\n"
)
RESET_RUN = 0x0300
RESET_JUMP_WORD = 0x14 // 2
RESET_SPIN_WORD = 0x24 // 2


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("emulator", type=pathlib.Path)
    args = parser.parse_args()
    port = free_port()
    (ROOT / "_obj_").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="hardware-strictness-", dir=ROOT / "_obj_") as temp:
        work = pathlib.Path(temp).resolve()
        (work / "config.cfg").write_text("ApiServer=0\nFrameRateLimiter=0\nResidentBootloader=0\nGuiPauseWhileOpen=0\n", encoding="utf-8")
        for name, text in (("spi", SPI_HEX), ("irq", IRQ_HEX), ("reset", RESET_HEX), ("stack", STACK_HEX)):
            (work / (name + ".hex")).write_text(text, encoding="ascii")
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

            def sram(addr, length=1):
                return command("READ_MEM SRAM %d %d" % (addr, length))["values"]

            def events(kind):
                status = command("DIAGNOSTICS STATUS")
                found = []
                for seq in range(max(0, status["events"] - 1024), status["events"]):
                    event = command("DIAGNOSTICS READ %d" % seq)
                    if event["kind"] == kind:
                        found.append(event)
                return found

            def load(name):
                command("LOAD_ROM WAIT " + str(work / (name + ".hex")))
                command("DIAGNOSTICS CLEAR")

            helptext = " ".join(command("HELP")["commands"])
            for name in ("STACK_PROBE FLOOR", "RESET_INFO", "SPI_TIMING", "RAM_INIT"):
                assert name in helptext, name

            # SPI_TIMING: a byte at fosc/2 takes 16 cycles, so SPSR read 21 cycles
            # after the write shows SPIF. An 8-cycle margin makes it read early.
            assert command("SPI_TIMING")["enabled"] == 0
            load("spi")
            run_frames(1)
            assert sram(SPI_SAMPLE)[0] & 0x80, "exact timing: transfer done after 21 cycles"
            timing = command("SPI_TIMING MARGIN 8")
            assert (timing["enabled"], timing["margin"], timing["jitter"]) == (1, 8, 0), timing
            command("MCU_RESET")
            run_frames(1)
            assert not sram(SPI_SAMPLE)[0] & 0x80, "8-cycle margin: SPSR sampled before the byte finished"
            assert sram(SPI_COUNT)[0] > 0, "transfers still complete with a margin"
            assert command("SPI_TIMING")["delayed_transfers"] > 100
            # Jitter 0-10 cycles: some samples land before completion, some after.
            command("SPI_TIMING MARGIN 0 JITTER 10 SEED 7")
            command("MCU_RESET")
            early = late = 0
            for _ in range(40):
                command("RUN_FRAMES 1")
                api.wait_run_complete(timeout=60)
                if sram(SPI_SAMPLE)[0] & 0x80:
                    late += 1
                else:
                    early += 1
            print("SPI_TIMING jitter samples: done %d, early %d" % (late, early))
            assert early and late, "0-10 cycles of jitter around a 5-cycle slack lands both ways"
            assert command("SPI_TIMING")["seed"] == 7
            command("SPI_TIMING MARGIN 2000", ok=False)
            command("SPI_TIMING MARGIN 1 JITTER 300", ok=False)
            command("SPI_TIMING MARGIN 1 BOGUS 3", ok=False)
            command("SPI_TIMING BOGUS", ok=False)
            assert command("SPI_TIMING OFF")["enabled"] == 0
            command("MCU_RESET")
            run_frames(1)
            assert sram(SPI_SAMPLE)[0] & 0x80, "OFF restores exact timing"

            # spi_interrupt_mid_transfer: only when the ISR itself writes SPDR
            # while the main loop's byte is in flight.
            load("irq")
            command("WRITE_MEM SRAM %d 0" % IRQ_FLAG)
            command("DIAGNOSTICS ENABLE")
            run_frames(2)
            assert sram(IRQ_COUNT)[0] > 0, "timer interrupt runs"
            assert not events("spi_interrupt_mid_transfer"), "an ISR that leaves SPI alone is not flagged"
            command("WRITE_MEM SRAM %d 1" % IRQ_FLAG)
            run_frames(2)
            clashes = events("spi_interrupt_mid_transfer")
            print("spi_interrupt_mid_transfer:", clashes[0] if clashes else None, "count", len(clashes))
            assert clashes, "ISR SPDR write during a main-loop transfer is flagged"
            assert all(e["pc_word"] in IRQ_ISR_WORDS for e in clashes), clashes[:3]
            assert all(e["detail"] in IRQ_MAIN_WORDS for e in clashes), clashes[:3]
            command("DIAGNOSTICS DISABLE")

            # STACK_PROBE FLOOR: the stack fixture reaches 0x0FF8, crossing a 0x0FFA
            # floor on every loop; 0x0FF0 is never crossed.
            load("stack")
            probe = command("STACK_PROBE FLOOR 0x0FF0")
            assert probe["enabled"] == 1 and probe["floor"] == 0x0FF0 and probe["floor_break"] == 0, probe
            command("MCU_RESET")
            run_frames(1)
            assert command("STACK_PROBE")["floor_hits"] == 0
            command("STACK_PROBE CLEAR")
            command("STACK_PROBE FLOOR 0x0FFA")
            command("DIAGNOSTICS ENABLE")
            command("MCU_RESET")
            run_frames(1)
            probe = command("STACK_PROBE")
            print("STACK_PROBE FLOOR:", probe)
            assert probe["floor_hits"] > 100, probe
            assert probe["floor_first_sp"] == 0x0FF9 and probe["floor_lowest_sp"] == 0x0FF8, probe
            assert events("stack_below_floor"), "stack_below_floor is raised with warnings on"
            command("DIAGNOSTICS DISABLE")
            command("STACK_PROBE FLOOR 0x0FFA BREAK")
            command("MCU_RESET")
            command("RESUME")
            deadline = time.monotonic() + 10
            while not command("RUN_STATUS")["paused"]:
                assert time.monotonic() < deadline, "FLOOR BREAK did not pause"
                time.sleep(.01)
            probe = command("STACK_PROBE")
            assert probe["floor_hits"] == 1 and probe["floor_break"] == 1, probe
            command("STACK_PROBE FLOOR 0x10", ok=False)
            command("STACK_PROBE FLOOR 0x0FFA STOP", ok=False)
            command("STACK_PROBE FLOOR", ok=False)
            assert command("STACK_PROBE FLOOR OFF")["floor"] == 0
            command("STACK_PROBE OFF")

            # RESET_INFO: power-on from MCU_RESET, then the program jumps to the
            # reset vector, then lets the watchdog reset it.
            load("reset")
            command("WRITE_MEM SRAM %d 0" % RESET_RUN)
            command("DIAGNOSTICS ENABLE")   # jump detection needs per-instruction checks
            command("MCU_RESET")
            info = command("RESET_INFO")
            assert info["cause"] == "power_on" and info["jump_detection"] == 1, info
            base = info["counts"]
            command("WRITE_MEM SRAM %d 0" % RESET_RUN)
            run_frames(10)
            info = command("RESET_INFO")
            print("RESET_INFO:", info)
            assert sram(RESET_RUN)[0] == 3, "jump, watchdog reset, then idle"
            assert info["cause"] == "watchdog" and info["previous_word_pc"] == RESET_SPIN_WORD, info
            assert info["counts"]["jump_to_reset_vector"] == base["jump_to_reset_vector"] + 1, info
            assert info["counts"]["watchdog"] == base["watchdog"] + 1, info
            command("DIAGNOSTICS DISABLE")

            # RAM_INIT: KEEP keeps SRAM over a reset, ZERO clears it, RANDOM with a
            # seed fills the same bytes on every reset.
            assert command("RAM_INIT")["mode"] == "keep"
            command("PAUSE")
            command("WRITE_MEM SRAM %d 0x5A 0xA5" % 0x0800)
            command("MCU_RESET")
            assert sram(0x0800, 2) == [0x5A, 0xA5], "KEEP keeps contents"
            assert command("RAM_INIT ZERO")["mode"] == "zero"
            command("MCU_RESET")
            assert sram(0x0100, 64) == [0] * 64 and sram(0x0800, 2) == [0, 0], "ZERO clears SRAM"
            ram = command("RAM_INIT RANDOM SEED 1234")
            assert ram["mode"] == "random" and ram["seed"] == 1234, ram
            command("MCU_RESET")
            first = sram(0x0100, 256)
            assert len(set(first)) > 100, "random fill"
            assert command("RAM_INIT")["last_seed"] == 1234
            command("MCU_RESET")
            assert sram(0x0100, 256) == first, "a seed repeats the same contents"
            command("RAM_INIT RANDOM")
            command("MCU_RESET")
            seed = command("RAM_INIT")["last_seed"]
            assert seed != 0 and sram(0x0100, 256) != first, "no seed: a fresh, reported seed"
            command("RAM_INIT RANDOM SEED", ok=False)
            command("RAM_INIT BOGUS", ok=False)
            command("RAM_INIT KEEP")
            print("PASS: SPI_TIMING margin/jitter, spi_interrupt_mid_transfer, STACK_PROBE FLOOR and BREAK, RESET_INFO power-on/jump/watchdog, RAM_INIT keep/zero/random")
        finally:
            try:
                api.command("QUIT")
            except Exception:
                pass
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    main()
