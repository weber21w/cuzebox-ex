# ESP8266 Emulation

The ESP8266 emulation layer is one of the most important parts of CUzeBox for networked Uzebox development.

It serves two jobs at once:

- emulate an ESP8266-like UART-attached module closely enough for Uzebox software that speaks ESP-AT
- provide practical development hooks so emulator users can inspect, route, and debug serial/network behavior without guessing blindly

This page documents the current model, the major code paths, the intended workflows, and the limits that matter during development.

## Scope

In CUzeBox, "ESP8266 emulation" means the virtual module available through the `ESP MODULE` serial route.

It does **not** mean every serial backend in the emulator. The other routes:

- `HOST SERIAL`
- `TCP SERIAL`
- `HOST MIDI`
- `VIRTUAL MIDI`
- `LOOPBACK`

are serial/UART endpoints, but they are not the ESP-AT emulation itself.

That distinction matters when debugging. A UART problem, a TCP serial problem, and an ESP-AT command problem are different failure classes.

## Design goals

The ESP layer tries to balance three things:

- good enough compatibility for Uzebox software that expects an ESP-AT style module
- clear development visibility, especially around UART transactions and module state
- bounded host-side cost so normal emulation stays practical on weaker machines

This is why the implementation is split into a few major layers instead of being one monolithic file.

## Main implementation files

The current ESP-related code is mainly organized like this:

- `cu_esp_at.c`
  - AT parser
  - module boot/reset behavior
  - command handlers
  - socket-facing send/receive orchestration
  - `+IPD` generation and module-side state transitions
- `cu_esp_ap.c`
  - SoftAP helpers
  - station/AP IP configuration helpers
  - virtual LAN overlay for emulator-to-emulator discovery and relay behavior
- `cu_esp_net.c`
  - lower-level socket work
  - host serial/TCP serial endpoint service
  - network helper functions shared by the ESP-facing logic
- `cu_uart.c`
  - AVR-facing UART model
  - UART timing/profiles
  - route dispatch
  - serial trace support
- `cu_esp.h`
  - shared ESP state, constants, route enums, and helper declarations

That split is intentional.

- `cu_uart.c` answers: "what bytes does the AVR side actually see?"
- `cu_esp_at.c` answers: "how does the virtual module behave once it receives those bytes?"
- `cu_esp_ap.c` answers: "what Wi-Fi/AP/LAN-overlay state exists around the AT layer?"

## High-level model

At a high level, the data path looks like this:

1. the AVR/Uzebox code talks to a UART
2. the UART layer applies the selected UART profile and route rules
3. when the route is `ESP MODULE`, bytes go into the ESP command/runtime layer
4. the ESP layer interprets AT commands, manages link state, and produces responses
5. responses come back through the same UART model toward the AVR

That means the AVR does not talk directly to sockets. It talks to a UART-attached peripheral model, and that model may open sockets or synthesize ESP-AT responses internally.

## UART interaction

The ESP module lives behind the same UART model used by the other serial endpoints.

That is useful because it means the emulator can expose and debug problems at the level the AVR actually experiences:

- baud mismatch
- framing mismatch
- disabled TX/RX
- delayed availability
- ready flags
- staged TX behavior in `BALANCED` and `DEBUG`

Current UART profiles are:

- `FAST`
- `BALANCED`
- `DEBUG`

For ESP bring-up, `BALANCED` is usually the best starting point. `DEBUG` is better when you need stronger observability or richer UART-side diagnostics.

See also [Serial and Endpoints](serial.md).

## Boot and reset behavior

The ESP model has its own startup/reset timing and emits module-style boot text and readiness transitions.

Important points:

- reset behavior is not treated as a raw socket reconnect
- the module has internal state that must be reinitialized on reset
- some network/AP/LAN-overlay paths are intentionally reset in coordination with module state so the emulator does not leave stale state behind

This matters when debugging because a bad session may be caused by:

- wrong UART configuration during early boot
- a legitimate AT parsing problem
- stale socket/link state that should have been reset
- a difference between a "module reset" and a "route/backend reconnect"

## AT command handling

The AT parser is implemented in `cu_esp_at.c` and covers a fairly broad set of command families.

The exact set evolves over time, but current code includes handlers for major areas such as:

### Basic module/system commands

Examples include:

- `AT`
- `ATE`
- `AT+RST`
- `AT+GMR`
- `AT+CIOBAUD`
- `AT+UART`
- `AT+IPR`
- selected `SYS*` commands

### Wi-Fi mode and join/scan commands

Examples include:

- `AT+CWMODE`
- `AT+CWJAP`
- `AT+CWQAP`
- `AT+CWLAP`
- `AT+CWLAPOPT`
- `AT+CWSAP`
- `AT+CWAUTOCONN`
- `AT+CWHOSTNAME`

### IP and network identity commands

Examples include:

- `AT+CIFSR`
- `AT+CIPSTA`
- `AT+CIPAP`
- `AT+CIPSTAMAC`
- `AT+CIPAPMAC`
- `AT+CIPDNS`
- `AT+CIPDOMAIN`
- `AT+PING`

### Connection management commands

Examples include:

- `AT+CIPSTART`
- `AT+CIPSEND`
- `AT+CIPCLOSE`
- `AT+CIPSTATUS`
- `AT+CIPMUX`
- `AT+CIPMODE`
- `AT+CIPSERVER`
- `AT+CIPSERVERMAXCONN`
- `AT+CIPSTO`
- `AT+CIPDINFO`

### Buffered receive mode

Examples include:

- `AT+CIPBUFRECVMODE`
- `AT+CIPBUFRECVLEN`
- `AT+CIPBUFRECVDATA`
- compatibility wrappers for `CIPRECV*`

### SNTP, SSL, and advanced networking

The current tree also includes handlers around:

- SNTP configuration/time queries
- selected SSL configuration commands
- mDNS
- DHCP control
- power/RF reporting and related commands

These areas are useful, but they should still be treated as implementation-defined unless you have tested the specific workflow you care about.

## User input modes

The ESP state tracks multiple user-input or parser modes, including:

- AT command mode
- send/payload mode
- passthrough-like modes
- unvarnished/raw-like handling modes

That matters because not every byte the AVR sends is interpreted as a fresh command line.

For example:

- `AT+CIPSEND` changes expectations about what the next bytes mean
- transparent/passthrough behavior changes whether bytes are packetized as AT traffic or forwarded as data

When debugging "the ESP stopped answering," always check whether the virtual module is still in the mode you think it is in.

## Socket and link model

The ESP layer tracks virtual links, protocols, and connection state separately from the AVR UART.

Important pieces include:

- single versus multi-connection mode (`CIPMUX`)
- protocol selection such as TCP, UDP, and SSL-flavored links
- link IDs
- per-link buffered receive state
- `+IPD` formatting and timing
- server/listener behavior

In other words, there are really two distinct protocols in play:

- UART between the AVR and the virtual module
- network sockets between the virtual module and the host/network

A game can have correct UART traffic and still fail because link state or socket policy is wrong.

## `+IPD` and receive behavior

Incoming network data is not delivered directly into AVR memory. It is converted into ESP-style receive indications, usually through the `+IPD` path.

The important implications are:

- AVR software sees receive data in ESP-AT terms, not as direct socket reads
- `CIPDINFO`, buffering mode, and link state change what the data looks like
- `+IPD` generation is budgeted so one busy connection does not monopolize the emulator

That budgeted design is deliberate. It helps keep host spikes under control.

## SoftAP and virtual LAN overlay

One of the more development-focused parts of the current ESP work is the virtual LAN overlay in `cu_esp_ap.c`.

This layer exists so emulator instances can behave more like discoverable/joinable ESP SoftAP peers without requiring real Wi-Fi hardware.

Current code includes support around:

- SoftAP advertisement
- station join flow
- DHCP-style lease handling
- emulator-to-emulator discovery via multicast
- relay/open/data/close control messages
- station/AP IP and MAC reporting

This is not a generic full Wi-Fi implementation. It is a targeted emulator-side overlay intended to support practical multiplayer and ESP-adjacent workflows.

## ESP Monitor

The **ESP Monitor** window is the first place to look when serial output alone is not enough.

It is intended to answer questions like:

- which serial route is active?
- which UART profile is active?
- what Wi-Fi mode is selected?
- is the module acting as station, SoftAP, or both?
- what is the current TCP serial state?
- which links are open?
- what host/port/protocol does each link think it has?
- what station/AP IP settings are active?

This is especially helpful for distinguishing:

- UART issue
- AT issue
- socket issue
- AP/LAN-overlay issue

## Serial Trace and ESP debugging

For ESP work, **Serial Trace** and **ESP Monitor** complement each other.

Use them together.

### Serial Trace tells you

- what the AVR actually transmitted and received
- whether bytes were scrambled because UART settings were wrong
- whether the timing looked transactional, such as `AT\r\n` followed by `OK\r\n`
- whether `BAD-BAUD`, `BAD-FMT`, `TX-OFF`, `RX-OFF`, or `SCRAMBLE` flags are involved

### ESP Monitor tells you

- what the virtual module thinks its internal state is
- whether joins, links, DNS, AP state, or TCP serial mode are the issue

A good rule is:

- if Serial Trace already looks wrong, fix UART first
- if Serial Trace looks sane but the module still behaves wrong, inspect ESP Monitor next

## Typical development workflows

### Bringing up ESP-AT code in a ROM

A practical sequence is:

1. select `ESP MODULE` as the serial route
2. start with UART profile `BALANCED`
3. open **Serial Trace**
4. reset the ROM and watch the initial transaction
5. verify simple commands such as `AT` and `AT+GMR`
6. move on to join, IP, and socket commands
7. open **ESP Monitor** if the AT dialogue looks sane but state seems wrong

### Distinguishing UART bugs from ESP bugs

If you suspect the ROM is not even talking to the module correctly:

1. use `LOOPBACK` or another known-good serial route to validate basic UART behavior
2. switch back to `ESP MODULE`
3. compare the traces

If the UART path is bad, fixing the ESP layer will not help.

### Comparing direct serial bridges with ESP emulation

If a project is meant to talk to an external bridge such as UzeSynthBridge, use `TCP SERIAL` or another direct route.

If a project is meant to talk to an ESP8266-style AT module, use `ESP MODULE`.

Those are different workflows and should not be conflated.

## Accuracy notes and limits

The ESP layer is meant to be useful and debuggable, not a cycle-perfect clone of a physical ESP8266.

Important limits to keep in mind:

- the AT firmware personality is emulator-defined, not guaranteed to match any one real firmware build exactly
- command coverage is broad but not guaranteed complete
- timing is shaped to be practical, not to reproduce every undocumented edge case of real firmware
- UART behavior is profile-based and intentionally trades strictness versus overhead
- already-consumed host audio or OS-managed network timing cannot be perfectly "rolled back" in the way pure game state can

That last point matters if your ROM combines ESP/network activity with rollback-sensitive gameplay systems.

## Troubleshooting checklist

When ESP behavior looks wrong, check in this order:

1. **Is the route actually `ESP MODULE`?**
2. **Does Serial Trace show sane command/response traffic?**
3. **Is the UART profile too strict or too loose for what you are testing?**
4. **Is the module in the mode you think it is in?**
   - AT mode
   - send mode
   - passthrough mode
5. **Does ESP Monitor show the expected Wi-Fi/link/IP state?**
6. **Are you testing a supported AT command path, or an unverified one?**
7. **Is the problem really a LAN-overlay or socket issue rather than AT parsing?**

## Recommended future expansion for this document

The most useful follow-up additions would be:

- screenshots of ESP Monitor and Serial Trace during a healthy ESP session
- a tested table of command families with notes on known-good workflows
- a small cookbook for:
  - `AT`/`OK`
  - join AP
  - query IP
  - open TCP connection
  - send and receive data through `+IPD`
- notes on how the LAN overlay should be used during multiplayer development
