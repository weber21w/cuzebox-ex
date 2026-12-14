# Match replay format (.cmr)

A match replay is a netplay match, saved so that it can be watched again (see
[netplay.md](netplay.md#match-replays)). The match's start state comes first,
then records: each frame's final inputs, the host's fingerprints, and any
repairs. `match_replay.c` writes and reads it; spectators receive the same
bytes, from the host, while a match is played (see
[netplay.md](netplay.md#watching-matches-live)). A stream holds a `REPEAT`
record at least every 15 frames, so it never holds frames back for long, and
it may stop without an `END` record when the host leaves.

All numbers are unsigned little endian. Strings are zero-padded and may fill
their field without a terminating zero.

## Header (4544 bytes)

| Offset | Size | Field |
|---:|---:|---|
| 0 | 8 | `CUEXMRP\0` |
| 8 | 4 | Version, 1 |
| 12 | 4 | Header size, 4544 |
| 16 | 32 | Netplay version name of the recording emulator, e.g. `v2026.12.13+1CC8F953` |
| 48 | 4 | Game ROM CRC32, as netplay compares it |
| 52 | 4 | Game ROM size |
| 56 | 64 | Game file name |
| 120 | 4 | Players: the number of inputs in each frame (1 to 8) |
| 124 | 4 | Players the recording emulator played (bit 0 = player 1), 0 for a spectator |
| 128 | 4 | Start time, Unix seconds |
| 132 | 4 | Reserved, 0 |
| 136 | 8 x 16 | Player names |
| 264 | 8 | Controller packet width of each player, 16 or 32 bits |
| 272 | 16 | Reserved, 0 |
| 288 | 4224 | Netplay start state, as the host sent it (EEPROM, random seed, SPI RAM size, resident bootloader, SD timing, SD card file list) |
| 4512 | 32 | SD card files both players had: bit i is the host's file i |

A reader plays a replay only when its own netplay version name is compatible
with the recorded one (`netplay_versions_compatible`), and with the same ROM.

## Records

Records follow the header, each starting with its type byte.

| Type | Bytes after the type | Meaning |
|---:|---|---|
| 0x01 | mask (1), then 4 for each player whose bit is set in the mask | The next frame. Players in the mask have these buttons; the others keep the buttons of the frame before (0 before the first frame). |
| 0x02 | count (2) | The next count frames are like the frame before, without events. |
| 0x03 | type, port, slot, length (1 each), data (length, up to 8) | A device event for the next frame: 1 multitap slot select, 2 multitap probe, 3 keyboard bytes. Events come before their frame's 0x01 record, at most 16 per frame. |
| 0x04 | frame (4), fingerprint (4) | The host's fingerprint of the machine at the start of that frame (see netplay.md). |
| 0x05 | frame (4), size (4), state (size) | The recording player took the host's state at the start of that frame (desync repair). |
| 0x06 | frame (4), result (1) | The game reported the match result: 1 player 1 won, 2 player 2 won, 3 draw. |
| 0xFE | frames (4) | The end, with the number of frames. Nothing may follow it. |

Frames are numbered from 0, the first frame after the synchronized reset. A file
without its end record (the emulator was closed during a match) still plays as
far as it goes. Fingerprint and repair records may come after the frame they
name. Readers reject unknown record types.

## Playing it back

1. Load the game.
2. Build the SD card from the files listed in the start state whose bit is set,
   as a joining player does.
3. Make the synchronized reset with the start state, as a joining player does.
4. Before each frame: if a repair names it, load that state; if a fingerprint
   names it, compare; then set each player's controller packet (with its width)
   and apply the frame's events.
