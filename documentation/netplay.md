# Netplay

This page starts with **how to use netplay** in the emulator, then moves into the developer-facing details.

Netplay in CUzeboxEX is built around rollback-style gameplay synchronization. The practical result is:

- both sides run the same game locally
- inputs are exchanged over the network
- short prediction windows are allowed
- if a correction is needed, gameplay state can be restored and resimulated

That makes netplay responsive, but it also means a few settings and debugging behaviors matter more than they would in a simpler lockstep design.

## Quick start

### Easiest path: Simple Netplay

The easiest flow is:

1. Load the ROM on the host side.
2. Open **Netplay**.
3. Choose **1. Simple Netplay**.
4. Enter a player name.
5. Either:
	- click **Host Game** to create a relay-backed room for the currently loaded game, or
	- enter a room code and click **Join Game**.
6. Open **Lobby**.
7. Mark both sides **Ready**.
8. Have the host start the match.

Important notes:

- **Host Game** requires a loaded ROM.
- **Join Game** can work even if the joining side has no ROM loaded yet, depending on ROM sync settings.
- If **Public Room** is enabled, the match is listed in the emulator lobby: **Browse Games**
  and the lobby page (see below) show it until someone joins.
- If a room is private, the joiner needs the room code.

### The emulator lobby

Simple Netplay hosts, joins and browses through a lobby server, set in
**Netplay Settings > Lobby server** (`NetplayLobbyServer` in `config.cfg`, default
`uzenet.us`; `host` or `host:port`, port 43810 by default). **DEFAULT** puts
`uzenet.us` back. The lobby is part of uzenet-relay, so a match is an ordinary
relay room: hole punching and relay fallback work as before.

The lobby only matches players who can actually play together:

- **Browse Games** lists the matches waiting for a player on your CUEX version.
  With **This game only** ticked (the default when a ROM is loaded) it lists
  only matches of that ROM.
- Joining a match hosted by another CUEX version is refused with
  `VERSION MISMATCH: HOST HAS <version>`.
- A match leaves the list once a guest joins.
- A public match can carry a short **Note** ("best of 3", "beginners
  welcome"), shown under it in **Browse Games** and on the lobby page.

While a hosted match waits, **COPY INVITE LINK** next to its room code copies
`https://<lobby server>/emu_lobby/?code=<ROOM CODE>` to the clipboard. A friend
who opens it sees the match picked out on the lobby page, with how to join it
from CUzeboxEX or in the browser.

The same lobby is shown at `https://uzenet.us/emu_lobby/`, which lists the
waiting matches with their room codes and notes, counts the players waiting and
playing on each version and, where the server installs it, lets a browser player
host or join with the browser build (relay only, see
[emscripten.md](emscripten.md#emulator-lobby-netplay)).

**Browse Games** also has the lobby chat, shared with the lobby page: type in
the box under it and press Enter or **SAY**. Messages go out under your netplay
name; the server keeps only the last ones, for up to an hour. While the window
is open the chat updates every few seconds in the background, also during a
match. When someone opens a public match, the server says so in the chat
("Lee is hosting Megatris - best of 3 - room ABC123") with a **JOIN** button,
or why this emulator cannot join it (being played, another game loaded, or not
listed for this version).

**LOOKING FOR A MATCH** asks for the loaded game ("Lee wants to play
Megatris", once a minute). Players who have that game loaded see **HOST IT**
under the request, and the chat line above tells you when someone hosts it.
Once Browse Games has been opened (or you asked), the emulator keeps checking
every 15 seconds with the window closed, while a game is loaded and no match
is running, and says on screen when someone hosts or asks for the loaded game.

**QUICK MATCH** (in Play Online and Browse Games) plays anyone: it joins the
match that has waited longest on your CUEX version, whatever the game, as long
as you can get that game. In order:

1. a waiting match of the game you have loaded;
2. a waiting match of a game you already have: any `.uze` in your ROM folder or
   its `uzenet-library` folder with the same CRC as the host's, whatever its
   file name;
3. the oldest waiting match whose game the game library has (below). A match
   whose game it does not have, has only in another build, or that fails to
   download is skipped for the next one.

When nobody is waiting, or no waiting game can be had, and a game is loaded,
it hosts that game for the next player instead. With no game loaded it joins
the match that has waited longest and plays **the host's copy**
(`... PLAYING LEE'S COPY OF ...`): the host sends its game over the match
connection, through the relay too (so also to and from the browser build), and
it is checked against the host's CRC. The copy is only kept in memory, never
saved to your ROM folder, so games from the library and your own files keep
matching the host's build exactly. Games up to 512 KB are sent this way; the
host can turn sending off (`NetplayRomSend=0`) or lower the limit
(`NetplayRomMaxSize`).

The host is told when someone joins its match, even while it plays something
else or the window is in the background: a line on screen, a short chime and,
where the system has it, a flashing taskbar button.

When a match played through the lobby ends (one player left, or the
connection dropped), Play Online shows **REMATCH** with whom you played. Either
player may press it first: the host reopens the same room, not listed this
time, and the guest keeps trying to join it for a minute. **NOT NOW** hides it.

A match whose host has gone quiet for 7 seconds (closed the emulator or lost
its connection without leaving) is no longer listed, before the relay drops it
after 15 seconds.

When a match is of a game you do not have loaded, **GET GAME & JOIN** (in
Browse Games and on the chat's match lines) and QUICK MATCH get it the same
way, from the game library of the lobby server's website (`https://uzenet.us`
for the default lobby) if you have no copy. The site lists each game's CRC, so
the exact build the host has is picked before anything is downloaded; a site
that lists no CRCs is searched by title, and the CRC is checked once the game
is loaded. Either way another build of the game is refused
(`THE LIBRARY HAS ANOTHER BUILD OF ...`). The game is saved to
`<rom folder>/uzenet-library/`, checked against the library's size and
SHA-256, and reused next time. The library is only used over https (redirects
included): a game from it runs in the emulator. This needs the site's public
game downloads setting on (it is on at uzenet.us) and a native build; the
browser build loads games from the page instead. A game not in the library
(a custom build, say) comes from the host, as above.

The server refuses a name someone else used in the lobby in the last hour
("SOMEONE ELSE USES THE NAME ..., PICK ANOTHER"), and messages with words it
blocks.

The Manual Online **Uzenet relay** section still uses `NetplayRelayHost`, so a
relay without the lobby can still be used with room codes. Scripts can use the
lobby through the API: `NETPLAY_LOBBY SERVER|NAME|LIST|NOTE|HOST|INVITE|CHAT|CHATLOG|ASK|QUICK|QUICK_STATUS|REMATCH|LIBRARY|JOIN|READY|START|LEAVE`
(see [api/commands.md](api/commands.md)); `tools/test_netplay_lobby.py` plays a
match between two local emulators that way.

### Fastest rule of thumb

- Use **Simple Netplay** first.
- Use **Manual Online** only when you specifically need direct UDP host/join or want to inspect the transport setup in more detail.
- Both players need compatible CUEX versions: releases whose emulation core and netplay protocol are the same play each other, whatever their release names (a release that only changes the GUI or tools still pairs with the one before). Each build sends its release name with a compatibility key, such as `v2026.12.12.1+CDE0CED6`; the key is made from the core's source files (`tools/netplay_compat.py` writes it to `netplay_compat.h`, and CI checks it is current), the netplay protocol version and its features.
  - Comments and layout in the core do not change the key. A code change in the core makes CI fail until the header is updated, one of two ways: `python3 tools/netplay_compat.py` for a new key (the safe choice, it splits the lobby from older releases), or `python3 tools/netplay_compat.py --same-emulation "why"` when the change cannot alter what a game sees frame by frame, such as host-only code that saves held SD files to the computer or the text of a message. The second keeps the key and records the reason in `netplay_compat.h`, where review sees it. If that call is wrong, matches still recover: netplay fingerprints the machine every second, reports a desync and repairs it from the host's state.
- If they cannot play, both are told which release each has. Builds from before this rule need the exact same release name.

## What is synchronized at match start

When the host starts the match it sends the guest its EEPROM contents, a random
seed, and its SPI RAM size, resident bootloader and SD timing settings. Both
sides then reset with cleared RAM. The match starts once the guest has all of it.

The guest plays on the host's EEPROM without writing it to disk, so the guest's
own save file is unchanged.

During a match the virtual SD card holds only the files that both players have,
in the same order, so different folders do not make the game run differently.
Files are not sent: a message names one that only you have, and the game may need
it on both sides. Of files over 64 KB, other than the game, only the size and the
ends are compared.

During a match the players check once a second that their games are still the
same. If they ever differ, both are told "NETPLAY OUT OF SYNC" and about when it
happened, and the match repairs itself: the joining player asks the host for its
machine state at a recent frame whose inputs both sides know, loads it in place of
its own and replays the frames since, the same way a late input is corrected.
Both are then told "NETPLAY REPAIRED". The state sent is the CPU registers, RAM,
EEPROM, SPI RAM and devices (about 7 KB for most games, more with SPI RAM), not the
game ROM, which both already have, nor the SD card, which each machine keeps.
A match repairs at most three times; after that, or if the state cannot be sent,
both are told to restart the match.

## Match replays

Each player's emulator saves every match to the `replays` folder (next to
`screenshots` and `savestates`), as `GAME_YYYY-MM-DD_HHMMSS.cmr`. To watch one, open
**Play Online**, click **WATCH A REPLAY** and pick it. Clear **SAVE EACH MATCH**
there to stop saving them (`SaveMatchReplays=0` in config.cfg). Matches shorter
than five seconds are not kept.

A replay holds the match's start state (the same state that both players started
from) and every frame's inputs once they are final. Watching it loads the game,
resets it from that state and plays the inputs back, so it shows exactly what
both players saw. A ten-minute match is a few dozen KB. Watching does not touch
your own saves: as for the joining player in a match, EEPROM and SD card changes
stay in memory, until another game is loaded.

Replays also hold the host's once-a-second fingerprints. If the game being
watched ever differs from them, "REPLAY DIFFERS FROM THE MATCH AT m:ss" says when.
This happens when the watcher's SD card lacks a file that the match used (you
are told at the start how many are missing), or the watcher's controller
settings for the match's players differ (a mouse in place of a pad). A replay
from a joining player whose game was repaired holds the host's state too, and
takes it at the same frame.

To watch a replay, you need a CUEX that can play netplay with the one that
recorded it, and the same game. The game is found when it is already loaded, or
in the loaded game's folder, the ROM folder or `roms/`. Loading another game
stops the replay, and it pauses at the end. Scripts use
`MATCH_REPLAY PLAY <path>|STOP|STATUS|SAVE [0|1]` (see [api/commands.md](api/commands.md)).
The file format is in [match-replay-format.md](match-replay-format.md).

**SHARE A REPLAY** uploads a replay to the lobby's site (uzenet.us) and copies
a link to the clipboard, such as `https://uzenet.us/emu_lobby/?replay=k7m2p9xq4t`.
The link plays the match in the browser emulator on the lobby page, which loads
the game from the site's game library by its CRC, or asks for the watcher's own
copy. The browser emulator can play replays from its own CUEX version only;
others can download the file there and watch it in CUEX. Shared replays are
kept 90 days (longer for players signed in on the site) and may be 4 MB at
most. Builds without downloads cannot share. Scripts use
`MATCH_REPLAY SHARE <path>` and `MATCH_REPLAY SHARED`.

## Watching matches live

Public lobby matches can be watched while they are played. **Browse Games**
lists them under the matches waiting for a player, marked **BEING PLAYED**, with
a **WATCH** button; the lobby chat's line for the match gets one too once it
has started. Watching works like a replay that grows: the host's emulator sends
its replay records to the lobby server as the match goes on, and yours plays
them about two seconds behind the players. Start watching late and it runs fast
(without sound) until it has caught up. When the players leave, it plays to the
end of what they played and says "THE MATCH ENDED (m:ss)". If the host starts
another match in the same room, watching moves on to it.

Hosts let others watch their public matches unless they clear **OTHERS MAY
WATCH MY PUBLIC MATCHES** in **Play Online** (`AllowSpectators=0` in
config.cfg); the line beside it says how many are watching. Private (code-only)
rooms are never streamed. The host sends a few hundred bytes a second, once,
to the lobby server, however many watch. Spectators need the game, a CUEX that
can play netplay with the host's, and the desktop CUEX: the browser emulator
can't watch yet. The lobby server keeps a match for a minute after its host
leaves, so those who are behind can see the end.

Scripts use `MATCH_REPLAY WATCH <room code>`, `MATCH_REPLAY STOP`,
`MATCH_REPLAY STATUS` (with `spectate`: `connecting`, `waiting`,
`catching_up` or `watching`), `MATCH_REPLAY SPECTATORS [0|1]`, and
`NETPLAY_LOBBY LIST WATCH` for the matches that can be watched. Lobby servers
need the spectating protocol (uzenet-main PROTOCOL.md, "Spectating"); on older
ones there is nothing to watch, and matches play as before.

## Rankings

The lobby server keeps a leaderboard per game, by player name. A lobby match
counts as played for both players once the guest has been in it for a minute,
or once it has a result. Games that say who won (the `EMU_HINT_MATCH_RESULT`
hint, see [hex-hints.md](hex-hints.md)) also count wins, losses and draws:
when the game gives a result, both players see "NAME WINS" or "THE MATCH IS A
DRAW", the match replay keeps it, and the host's emulator reports it with the
two players' names. Players are ranked by wins, then matches played, then
fewest losses. The default name "Player" is not ranked.

**Play Online → RANKINGS** shows the loaded game's leaderboard (**THIS GAME**)
or everyone's across all games (**ALL GAMES**), eight at a time; the lobby web
page has it too. Names are not accounts: anyone can play under any name not in
use at the time, so rankings are for fun, not proof.

Scripts use `NETPLAY_LOBBY RANKINGS [ALL] [OFFSET]`, and `MATCH_REPLAY STATUS`
gives `result` and `result_frame` of the match being played.
`MATCH_REPLAY RESULT 1|2|3` acts as if the game gave the hint, for testing.

## Main ways to connect

### 1. Relay room

This is usually the best first choice.

Use it when:

- you want the easiest setup
- you do not want to deal with manual UDP addressing first
- you want room codes and public room browsing

Current defaults used by the UI include:

- relay server host: `uzenet.us`
- relay server port: `43810`

Typical relay flow:

- host creates a relay room
- host gets a room code
- guest joins using the room code
- both sides enter the lobby
- seat assignments and readiness are coordinated there
- gameplay starts after the host begins the match

The relay path can also try to upgrade to a direct UDP path later if the rendezvous succeeds.

### 2. Direct UDP host/join

Use **2. Manual Online** when you want manual control.

The direct UDP controls expose:

- remote host
- remote UDP port
- local UDP port

Typical direct flow:

- on the host side, click **Host Game**
- on the guest side, enter the host address and UDP port, then click **Join Game**
- leave the local UDP port blank if you want the client side to auto-pick a port

The common default gameplay UDP port is `43800`.

Direct UDP is useful when:

- both sides can reach each other directly
- you want to test transport behavior without involving relay room management
- you are debugging lower-level connection issues

## Lobby flow

The lobby is where the pre-match session becomes concrete.

Things you can do there:

- set local display name
- set per-pad labels
- assign or request seats
- mark ready/unready
- start the match if you are the host
- exchange chat messages

Important behavior:

- the host is authoritative for seat assignment
- changing seats clears ready state
- both sides should be ready before the host starts the match

For multiplayer games with more than one owned pad per side, the lobby is where seat ownership and pad mapping become visible and editable.

## Settings that matter most

Open **Netplay -> Settings** for the main tuning controls.

### Rollback window

This is the number of frames that can be predicted ahead before the local side stalls.

In the UI this is described as:

> Frames predicted ahead before stall

Practical guidance:

- lower values reduce how far prediction can drift
- higher values can feel smoother over latency, but increase rollback work when corrections happen
- start conservative, then adjust upward only if you need it

### Input delay

This is a fixed local input delay in frames.

Practical guidance:

- lower delay feels more immediate
- higher delay can reduce how often prediction is needed
- for stable links, keep it small
- for harder network conditions, a small intentional delay can improve behavior

### ROM sync mode

The UI currently supports these modes:

- **Off**
- **Missing**
- **Mismatch**
- **Always**

Use cases:

- **Off**: both sides are expected to manage ROM loading themselves
- **Missing**: send the ROM only when the peer has none
- **Mismatch**: send when ROM identity does not match
- **Always**: always offer/supply ROM transfer

### Send ROM / Receive ROM

These control whether the local side is allowed to:

- send a ROM to the peer
- accept a ROM from the peer

This is useful when one side is the authoritative source for a known-good build.

### Network interface

If the machine has multiple interfaces, the settings page lets you choose the one netplay should use.

This is especially useful when:

- testing on a machine with VPNs or multiple adapters
- separating IPv4/IPv6 behavior
- forcing a specific interface during troubleshooting

## Typical usage recipes

### Hosting a normal session through relay

1. Load the ROM.
2. Open **Netplay -> Simple Netplay**.
3. Enter your name.
4. Choose whether the room should be public.
5. Click **Host Game**.
6. Share the room code with the other player if needed.
7. Open **Lobby**.
8. Check seat ownership and ready state.
9. Start the match.

### Joining a relay room

1. Open **Netplay -> Simple Netplay**.
2. Enter your name.
3. Enter the room code.
4. Click **Join Game**.
5. Wait for the room and assets to synchronize.
6. Open **Lobby**.
7. Mark ready.

### Testing direct UDP manually

1. Open **Netplay -> Manual Online**.
2. On one side, click **Host Game** and note the local UDP port.
3. On the other side, enter the host address and that UDP port.
4. Leave local blank for auto-port unless you are deliberately testing fixed port behavior.
5. Click **Join Game**.
6. Check **Status** and **Lobby**.

## What to look at while debugging a session

Useful windows:

- **Netplay -> Status**
- **Lobby**
- **Settings**
- the message log / status text in the main UI

Things worth checking first:

- are both sides on the same ROM or expected ROM sync behavior?
- did both sides reach the lobby?
- are both sides ready?
- did the session start?
- is transport direct UDP, relay, or relay-assisted direct?
- are rollback window and input delay set sensibly?

## Troubleshooting from a user point of view

### "We connected, but the match will not start"

Check:

- both sides are in the lobby
- seat assignments are valid
- both sides are ready
- the host actually clicked start

### "The guest joined with no ROM"

That can be valid if ROM sync is enabled and the host is allowed to send the current game.

Check:

- send/receive ROM settings
- ROM sync mode
- ROM TCP port / transfer allowance

### "One side stalls and then catches up"

That is expected behavior in a rollback-oriented model.

The local side may predict ahead until it reaches the rollback window. After that it waits for missing remote input.

### "The other player's connection dropped"

A match doesn't end the moment the other player goes quiet. After 1.5 s the
screen says **WAITING FOR** their name, with how long it still waits, and the
game holds where it is. If they come back within 30 s, from the same address
or a new one (Wi-Fi to mobile data, a restarted router), the screen says
**IS BACK** and the match goes on where it stopped. Inputs missed meanwhile
are sent again, and if the games still came apart, the usual desync repair
fixes it. After 30 s the match ends as before.

A match playing over a direct path moves to the lobby server once the other
player has been quiet 1.5 s (the lobby server follows a player to a new
address), and direct punching starts again. When the lobby server sees a
player come back from a new address, it tells both emulators, so the new
direct path can be found. The lobby server keeps a quiet player's place in a
match for 35 s. An older lobby server keeps it for 15 s, and against a
player with an older release the match still ends after 5 s.

`NETPLAY_STATUS` reports `peer_quiet_ms` (0 until 1.5 s of silence) and
`rejoin_wait_ms`. `tools/test_netplay_rejoin.py` tests this end to end.

The browser emulator does the same. If the relay stops answering it opens a new connection, about 3 to 6 seconds after the old one went dead, and keeps trying until the 30 seconds are up.

### "The music seems behind after a stall"

That is a known consequence of audio not being truly rollback-safe.

CUzeboxEX now intentionally flushes queued local audio at rollback-correction and stall-entry boundaries so stale audio does not keep trailing behind corrected gameplay state.

That behavior is the least-wrong compromise because audio already handed toward the host device cannot be reliably unplayed.

### "The relay room exists, but direct transport never becomes active"

That can still be a valid session.

Relay mode may continue to carry the gameplay traffic if direct UDP punch-through is unavailable or unsuitable.

## Developer details

## Mental model

The useful split is:

- **gameplay state** can be rolled back and resimulated
- **host audio output** cannot be truly rolled back after the host device has begun consuming queued samples

That one distinction explains a lot of the implementation behavior.

## Runtime pieces to keep in mind

Useful concepts exposed by the runtime and UI include:

- local frame
- remote frame/input state
- rollback window
- input delay
- predicted vs stalled state
- resimulation range
- lobby readiness and seat ownership
- ROM identity and ROM transfer state
- relay mode vs direct transport

The emulator also tracks compatibility-related identity such as:

- ROM CRC
- build ID
- feature flags
- local/peer player mask

## Rollback behavior

At a high level:

1. local emulation advances using local input and available remote input
2. if remote input for a predicted frame later arrives and differs from the prediction, a correction is applied
3. an older checkpoint is restored
4. affected frames are resimulated up to the current point

The current runtime UI also exposes whether:

- any prediction occurred
- a stall occurred
- a resimulation was applied
- what frame range was resimulated

## Audio behavior during rollback and stalls

The current development behavior is intentionally conservative.

On rollback-correction or stall-entry boundaries, emulator-side queued audio is flushed so stale audio does not continue playing after corrected gameplay state has advanced.

Why this is done:

- the host audio device consumes samples asynchronously
- the emulator cannot reliably know exactly which queued samples have already been played
- trying to "roll back audio" after host consumption starts is more error-prone than flushing and resuming from the corrected state

So the policy is:

- keep gameplay state authoritative
- discard queued local audio when a correction boundary makes that necessary
- accept a discontinuity as less wrong than letting stale music or sound effects trail behind

## Relay and direct path details

The relay flow is not just a dumb tunnel.

The runtime tracks whether:

- relay mode is active
- a room is established
- a peer is present
- a direct UDP candidate exists
- a direct path was successfully established

So a relay-backed session can move through states like:

- relay room created or joined
- peer discovered through relay
- direct UDP punch attempted
- direct path established
- or relay transport retained if direct path is not available

That is why a session may still function correctly even if it never upgrades to direct transport.

## ROM synchronization details

ROM synchronization is a separate concern from gameplay packet exchange.

The runtime tracks:

- local and peer ROM CRC
- local and peer ROM size
- ROM TCP port capability
- whether transfer is needed
- whether the current ROM is present and sendable

The practical point is:

- compatibility decisions can happen before gameplay really begins
- one side may be allowed to bootstrap the other side into the correct ROM image depending on policy

## Suggested debugging order for developers

When diagnosing a netplay problem, check in this order:

1. **Build compatibility**
	- same feature set?
	- same ROM identity?
	- same expected player mask/max players?
2. **Transport state**
	- connected?
	- direct UDP, relay, or relay-assisted direct?
	- correct interface selection?
3. **Lobby state**
	- seat ownership valid?
	- both sides ready?
	- host started the match?
4. **Runtime rollback state**
	- stalling?
	- resim ranges large?
	- input delay and rollback window reasonable?
5. **Audio symptoms**
	- gameplay desync, or only audio behavior after correction?

## Useful future documentation additions

Good follow-up additions for this page would be:

- screenshots of the Simple Netplay, Settings, Status, and Lobby windows
- a complete annotated host/join example
- a dedicated page for relay room browsing and public room flow
- API examples for automated netplay testing
- a developer note on checkpoint cadence and rollback cost


## Deterministic smart-device input

Traditional rollback netplay only needs per-frame controller state. CUzeboxEX now also has a second class of deterministic inputs for selected-slot smart devices such as keyboard dongles and tap control.

The important rules are:

- packet devices still synchronize as per-seat packet state
- tap slot selection and probe are synchronized as decoded events, not as raw LATCH/CLOCK/DATA wiggles
- keyboard bytes are synchronized as decoded events with an explicit target simulation frame
- haptic commands are **not** synchronized because they are local side effects and do not affect gameplay

### Frame-boundary keyboard visibility

Keyboard bytes are visible only at frame boundaries. This applies to both:

- local host keyboard input
- remote keyboard bytes received over netplay

That rule is deliberate. It prevents a game from seeing a keyboard byte in the middle of a frame on one peer but only at the next frame boundary on another peer. Even if game code polls the dongle multiple times in one frame, the visible queue content is stable for that whole frame.

The practical behavior is:

1. host key activity is converted into keyboard bytes
2. those bytes are staged for a specific simulation frame
3. at the start of that frame, the bytes become visible in the emulated dongle queue
4. the game may then consume them any number of times during that frame

This is less cycle-accurate than allowing immediate mid-frame visibility, but it is much safer for deterministic rollback.

### Why decoded events are used instead of raw bus replay

Raw multitap or UzeBus edge traffic is not synchronized across the network. Instead, netplay exchanges the meaningfully decoded results:

- tap select
- tap probe
- keyboard bytes
- packet state

That keeps the protocol smaller, easier to validate, and easier to replay during rollback resimulation.

### Current limits

- full packet-seat netplay is extended to 8 logical seats so both P1 and P2 can each have a 4-slot tap
- keyboard bytes are deterministic at frame boundaries
- remote haptics are intentionally omitted
- raw generic UzeBus traffic is not yet treated as a completely general synchronized device channel

## Tap and selected-slot device events

CUzeboxEX does not synchronize raw controller-line activity for UzeTap or selected-slot UzeBus devices. Instead, netplay synchronizes decoded events at deterministic frame boundaries:

- tap select (`TAP_SELECT`)
- tap probe-next-read (`TAP_PROBE`)
- keyboard byte injection (`KBD_BYTES`)

These events are stamped to a target simulation frame and injected at frame start during live simulation and rollback resimulation. This keeps tap-selected slot state, probe visibility, and keyboard queue visibility deterministic across peers.

Remote haptic events are intentionally not synchronized because they do not affect gameplay state; haptics remain local-only side effects.


## Topology matching

Netplay now requires both peers to agree on the effective input topology used for emulation:

- tap present on P1/P2
- active slot and probe state on each port
- the device each slot presents to the game: its type, options and haptic setting

Host bindings do not need to match, but the emulated topology must. If the peers disagree, CUzeboxEX will reject the session as an input-topology mismatch.

Which virtual device number fills a slot, what drives it (keyboard, gamepad) and
its current buttons are not compared. A slot without a virtual device reads as a
plain pad, so it matches a `Pad16`: a profile using the built-in pads (the native
default) plays one with two `Pad16` devices (the browser default).


## Input Trace Window

CUzeboxEX now includes an **INPUT TRACE** tool window. It records per-frame packet snapshots for all emulated seats plus applied decoded device events such as tap select/probe and keyboard byte visibility. This is intended for debugging topology, rollback timing, and keyboard/tap behavior without reading raw controller line traffic. The trace window now also supports basic **filtering** (frames/tap/keyboard, P1/P2) and **export** of either the filtered view or the full captured buffer to text files.
