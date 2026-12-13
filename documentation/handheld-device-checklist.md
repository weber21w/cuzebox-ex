# Handheld device test checklist (RGB30, PortMaster)

The CI tests cover the package layout and the launcher with a stand-in program.
These checks need a real device. Use the latest test build: Actions → "RGB30
PortMaster test build" → the newest run → artifact
`cuzebox-rgb30-portmaster-test` (it has `cuzebox-rgb30-portmaster.zip`, this
list, and the glibc version the build needs).

Installing on ROCKNIX or dArkOS is covered in
[handhelds-rgb30.md](handhelds-rgb30.md). Note the firmware and its version,
and the PortMaster version, at the top of your report.

## Install and launch

- [ ] The ZIP installs from `autoinstall` and **CUzeboxEX** appears in Ports
      (on ROCKNIX, after deleting an unused `ports_scripts` folder).
- [ ] It starts from Ports with no ROM, showing the bootloader or game list.
- [ ] A ROM launched from the frontend with the port (if your setup can) starts.
- [ ] A `.uze` ROM placed beside the binary in `CUzeboxEX/` loads from the GUI.
- [ ] A `.hex` ROM loads (a full flash load).

## Controls: SDL (the default, no `joy.gptk`)

- [ ] D-pad and face buttons work in a game (try two different games).
- [ ] **L1 + R1 + Start** opens and closes the controller menu.
- [ ] In the menu, the d-pad moves the cursor and A selects.
- [ ] The analog stick moves the GUI cursor. *Dan reported this works under
      ROCKNIX with gptokeyb but not under dArkOS; please note what you see.*
- [ ] The virtual keyboard can type a file name.
- [ ] **Start + Select** quits back to the frontend.
- [ ] No button press counts twice.

## Controls: gptokeyb mode

Put a `joy.gptk` mapping in `CUzeboxEX/` (Dan's from PR #10 works), or set
`CUZEBOX_GPTOKEYB=1` in the launcher's environment, then repeat:

- [ ] Game controls work, and no press counts twice. If one does, say which buttons.
- [ ] The analog stick moves the GUI cursor, on ROCKNIX and on dArkOS.
- [ ] **Start + Select** still quits, and gptokeyb is gone afterwards
      (no stray key presses in the frontend).

## Video, sound and speed

- [ ] Fullscreen, with the aspect ratio kept (black bars on the square screen).
- [ ] Sound plays without crackling over a few minutes of play.
- [ ] Speed holds at full speed (60 fps) in a demanding game. Name the game.
- [ ] No crash or restart over 10 minutes. If it restarts, try the undervolt
      setting in handhelds-rgb30.md and say whether that fixed it.

## Saves

- [ ] A game's EEPROM save (a high score) is there after quitting and relaunching.
- [ ] A save state made from the menu loads after relaunching.
- [ ] Settings changed in the menu are kept after relaunching.
- [ ] A game that writes to the SD card: its existing files are updated. A
      new file shows the "not saved, allow new SD files?" notice or question.
- [ ] Turning the device off from the frontend's power menu while a game
      runs, then relaunching, keeps saves made before that.

## Report

For each failed item: the firmware, the game, what you did and what happened.
Also attach `CUzeboxEX/config.cfg`, and the output of launching it from SSH, if you
can (`/roms/ports/CUzeboxEX.sh` on ROCKNIX). Open an issue at
https://github.com/weber21w/cuzebox-ex/issues, or comment on the PR the build came from.
