
ESP-preserving UART endpoint revision
-------------------------------------
The ESP8266 UART path is retained from the pre-unified implementation. TCP Serial is an endpoint queue behind that UART boundary; see `ESP_PRESERVING_UART_ENDPOINT.md`.


CUzebox emulator
==============================================================================

:Author:    Sandor Zsuga (Jubatian)
:License:   GNU GPLv3 (version 3 of the GNU General Public License)




Overview
------------------------------------------------------------------------------


This is a currently experimental emulator for the Uzebox game console written
entirely in C, using SDL 2.

It can be compiled with Emscripten as well for providing games embedded in web
sites. For games it supports it works better than the Uzem emulator.

For building, use the Make_config.mk file to specify target platform.
Currently it should build for Linux and Emscripten, and Windows as cross
compile target using mingw32-gcc (I can not test native compiles for that
platform since I don't have the OS).




Controls
------------------------------------------------------------------------------


On the keybouard, you can control Player 1's SNES controller as follows:

- Arrow keys: D-Pad
- Q: Button Y
- W: Button X
- A: Button B
- S: Button A
- Enter: Start
- Space: Select
- Left shift: Left shoulder
- Right shift: Right shoulder

The emulator itself can be controlled with the following keys:

- ESC: Exit
- F1: Toggle keyboard dongle emulation*
- F2: Toggle low quality display (faster, but blurry and ugly)
- F3: Toggle debug informations (slightly faster with them off)
- F4: Toggle frame rate limiter
- F5: Toggle video capture (only if compiled in)
- F6: Cycle through mouse scaling (cycle to the end to disable, again to enable)
- F7: Toggle frame merging (slower, eliminates flicker in some games)
- F8: Toggle keymap between SNES and UZEM (Default: SNES)
- F9: Pause / Unpause
- F10: Advance a single frame
- F11: Toggle full screen
- F12: Toggle between 1 player and 2 player controller allocation

You can direct keyboard input to Player 2's SNES controller by holding down
either ALT key. When the keyboard dongle emulation is active(and a game request
it), all keyboard input is passed to the program. See notes below for details.

The UZEM keymap maps the buttons of the SNES controller according to the Uzem
emulator with the addition that 'Y' also triggers an SNES Y button press (so
the mapping is useful on a QWERTZ keyboard). It is not recommended for
developing games with complex controls since its layout differs much to the
layout of the real controller.

If you have two (physical) game controllers, the emulator will start with two
player controller allocation (so one of the controllers belong to Player 1,
the other to Player 2), otherwise it will start with one player (both the
keyboard and a single game controller will belong to Player 1). The keyboard
always belongs to Player 1.

If you want to see how fast the AVR core can possibly run, turn off debug
informations and use a small display while the frame rate limiter is off. On
computers where the AVR core can actually run very fast this will still have
some rendering (and notably blit to screen) overhead (since the frames are
still fully rendered even then).

The Emscripten build can be maximized to full screen with the browser's full
screen option.




Emulated components
------------------------------------------------------------------------------


Currently the following features are implemented:

- AVR core with cycle perfect emulation.
- Core AVR peripherals as necessary to run Uzebox games.
- Sound and video output (frame rate synchronized to host if possible).
- SNES controllers (keyboard for Player 1, game controllers for both).
- EEPROM including saving its contents alongside the emulated game.
- SPM instruction and related elements necessary for bootloader emulation.
- SD Card read and write (writing didn't see much testing yet).
- SPI RAM.
- UART(partial, including host serial devices and host MIDI routing)
- ESP8266(partial).
- Keyboard.
- JAMMA.
- 
Currently lacking but planned:

- Emulator state saves (snapshots).
- Mouse (Uzebox's SNES mouse).

Notes:

The SD card emulation is fairly capable, it has several compile time
constants in the cu_spisd.c file which you may adjust. You can set them to
emulate a strict SD card breaking several existing games, but which can help
you developing more robust SD code.

The SD write feature is sandboxed within the directory of the game. It doesn't
emulate subdirectories. You may only override existing file contents, expand
files or create new ones, it should be capable to track these operations if
you write the FAT first.

When CUzeBox is started without an explicit ROM, it boots its compiled-in
Bootloader 5 image. A configured Bootloader.hex, when present, overrides that
compiled-in boot section. A different bootloader can also be started by passing
its .hex file as the emulator ROM. The virtual SD card is composed from files
in the same directory. Note that the emulator can not remember what
the bootloader wrote last time into the flash. (So you can not start the last
selected game with the 0.4.5 bootloader as it recognizes the game by a CRC
written in EEPROM, not by flash content. The 5.x.yy bootloaders work fine)

You may also enable a resident bootloader in config.cfg with
ResidentBootloader=1. CUzeBox contains a compiled-in copy of the project
Bootloader 5 image, so Bootloader.hex is not required. If the configured
ResidentBootloaderFile (Bootloader.hex by default) exists, its 4 KiB boot
section overrides the compiled-in image. With a resident bootloader present,
BOOTRST remains enabled as on Uzebox hardware: power-on, watchdog and CPU
resets enter the bootloader first, while Bootlib calls may jump directly into
the same resident boot section.

The compiled-in image is generated from ``Bootloader.hex`` by
``tools/bootloader_hex_to_c.py``. A normal ``make`` regenerates
``bootloader_builtin.h`` whenever the root Bootloader.hex is newer. Use
``make regen-bootloader`` to explicitly refresh it (the generator can also
search subdirectories), or ``make check-bootloader`` to verify that the
checked-in header matches the HEX image. If Bootloader.hex is intentionally
absent, normal builds keep using the checked-in generated header.

In ROMs that trigger the keyboard dongle activation, it will automatically
start. This will in turn capture all keyboard input (to the ROM), and you
will no longer be able to use emulator hotkeys. To disable this "passthrough"
mode, use Ctrl+F1. This is similar to unplugging the dongle from Uzebox. You
can re-enable it at any time by pressing F1.

In ROMs that utilize the mouse, you may use F6 to cycle through various scaling.
If you cycle all the way to the end, it will disable the mouse, which can be
re-enabled by pressing F6 again. If keyboard dongle "passthrough" mode is active
you will need to use Ctrl+F6 to modify mouse settings. This allows use of  mouse,
or not, keyboard dongle, or not, or both. The emulated mouse will always use P1
and the emulated keyboard dongle will always use P2. This will bypass the gamepads
for that port. You can disable either peripheral and it will automatically allow
gamepad data again for the corresponding port.

JAMMA ROMs that use rotated displays can be simulated. The proper bits in the .uze
file must be set for this to take place, as there is currently no manual option to
set this in game.

The ESP8266 emulation is configured through config.cfg now, in the same file as the rest of the emulator settings. If the ESP section is missing, it will be appended automatically on first load. Several options are available that will be documented later...

Emscripten notes
------------------------------------------------------------------------------


After setting up Emscripten so it is capable to compile examples, at least on
Linux compiling the emulator should require the following steps:

- In "Make_config.mk", adjust the target (TSYS) to "emscripten".
- Copy a game renamed as "gamefile.uze" in the source tree.
- Run "Make".

The game can also be a .hex file (but needs to be renamed to "gamefile.uze").
This game will be added to the build's virtual filesystem.

A "cuzebox_minimal.html" file is also provided to demonstrate the Emscripten
build, which contains the bare necessities to start the compiled emulator in a
browser.

To get the minimal size for your build, you can set the following flags in
"Make_config.mk":

- FLAG_NOCONSOLE: This removes all console output. Normally console output
  shouldn't be really necessary (but test whether the game can be loaded all
  right first with a native compile or an Emscripten build with console
  output on).

- FLAG_SELFCONT: Integrates the game within the emulator. This removes the
  Emscripten virtual filesystem saving more than 100 KBytes, but it is only
  capable to work with games which don't need the SD card.

A compiled game needs the "cuzebox.js", the "cuzebox.html.mem" and either the
"cuzebox.html" or "cuzebox_minimal.html" files to function. It also needs
"cuzebox.data" if it was built with FLAG_SELFCONT set zero (default).




Video capture
------------------------------------------------------------------------------


By default the video capture feature is not compiled in. You can enable it in
Make_config.mk.

To use it, you need ffmpeg installed with the H.264 (libx264) encoder. The
finished recording is an MP4 containing H.264 High Profile 4:2:0 video and AAC
audio, chosen for compatibility with current Linux, Windows, and macOS players.

You can toggle capturing with F5 during running the emulation: you may use it
multiple times to capture only sections of a session. The DUMP VIDEO window
also provides a RESET FIRST option. When enabled, starting a recording resets
the loaded ROM while capture is still off, then begins with the first
post-reset emulation frame. The setting also applies to F5 and is saved in
`config.cfg` as `VideoDumpResetFirst`. During capture the emulator writes a
lossless temporary stream to allow running reasonably well.

The video capture is independent of the frame rate management: you will get
perfect continuous 60 FPS video even if the emulator slows down or skips
frames due to being unable to keep up with the task.

When capture stops (or the emulator exits), it launches a slower final encoding
step which produces a 720p MP4. Lossless temporary video is retained only when
an encoder or muxing step fails; the corresponding `~temp*.err` or
`~capturemux.err` file contains the ffmpeg error.

Note that the state of frame merging (F7) notably affects the performance of
video captures and the output size. Having it on results in larger video
sizes, slower encoding, and worse emulation performance. It should be turned
off for games which don't need it, but should be kept on where necessary (if
the game in question uses some type of sprite rotation or effect based on
rapidly alternating between two images).


## macOS build

Set `TSYS=macos` (or `TSYS=osx`) in `Make_config.mk` for a native macOS build. The makefiles now auto-detect SDL2 using `sdl2-config`, `pkg-config`, or Homebrew `brew --prefix sdl2`, so a typical setup only needs Xcode Command Line Tools plus SDL2 installed.

## Raw TCP Serial diagnostics

The TCP Serial development build can write per-instance CSV transport logs and
show live socket/UART counters. See `TCP_SERIAL_DIAGNOSTICS.md` for the local
server/client test procedure and `tools/analyze_tcp_serial_logs.py` for paired
log analysis.

## HSYNC-polled UART and TCP Serial

TCP Serial is a passive endpoint behind the established CUzeBox UART model.
Host socket servicing is not performed by AVR `UCSR0A` or `UDR0` accesses; the
Uzebox kernel may poll UART flags from HSYNC without causing host `send()` or
`recv()` calls. See `HSYNC_POLLED_UART_TCP.md`.

## Poll-buffered raw UART endpoints

Raw TCP/host-serial/MIDI/loopback routes preserve the AVR USART UDR + shift-register
behavior even under the FAST UI profile and bypass ESP8266 AT parsing. See
`POLL_BUFFERED_TCP_UART_FIX.md` for the Catacombs link test and diagnostics.
