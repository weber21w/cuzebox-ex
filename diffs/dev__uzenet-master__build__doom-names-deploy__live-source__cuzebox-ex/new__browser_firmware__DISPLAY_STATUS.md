# Display names and compact status

These are fixed UART v4 additions, opcodes 28–31. No capability negotiation
is required. Existing raw NAME_GET/PROFILE_GET and network packets are unchanged.
The ESP and CUzeboxEX endpoint implement the same API.

Requests use the existing tagged framing and cached retry rules. Payloads below
exclude the request type, tag and opcode; replies exclude the reply type and tag.

| Opcode | Request payload | Successful reply payload |
|---|---|---|
| 28 NAME_FORMAT | mode, fallback | OK |
| 29 NAME_MAP | offset, 1–21 replacement bytes | OK |
| 30 DISPLAY_NAME | seat, maximum length (1–20) | OK, seat, count, count bytes |
| 31 COMPACT_STATUS | empty | OK, phase, reason source, reason, missing seat mask |

NAME_FORMAT and NAME_MAP are accepted only before START. Modes are 0: printable
ASCII unchanged; 1: ASCII a–z converted to A–Z; 2: custom table. Reset defaults to
mode 0 and fallback `?`. Fallback and replacement bytes must be printable ASCII
(32–126). Selecting custom mode initializes all 95 entries to fallback. Upload
entries in chunks, where offset 0 maps space and offset 94 maps `~`. Invalid
chunks are rejected atomically. Repeating NAME_FORMAT in custom mode resets the
table; transaction retries use the cached response and do not reset it again.

For uppercase names, send NAME_FORMAT `[1, '?']` before START. For a restricted
font, send `[2, '?']`, then NAME_MAP chunks containing supported characters and
their replacements. Store the table in AVR flash and upload at most 21 bytes
per request; no complete AVR RAM copy is required. If the font lacks `?`, select
a supported fallback such as space. A complete table takes five chunks.

DISPLAY_NAME is available for active seats once the metadata service is ready,
including the ready lobby. An unknown name returns WAIT; an unavailable session
returns NOT_READY. Names are truncated to the requested length without a trailing
NUL. The stored name remains unchanged. Bytes outside printable ASCII each map
to fallback: there is no Unicode decoding or transliteration. A multibyte input
can therefore produce multiple fallback characters. Default ASCII/uppercase modes
cannot infer missing font glyphs; use the custom table for that restriction.

## Status values

| Phase | Meaning |
|---|---|
| 0 | Idle |
| 1 | Connecting / obtaining session ticket |
| 2 | Binding initial session |
| 3 | Waiting for players or first lobby roster |
| 4 | Waiting for readiness |
| 5 | Synchronizing, barrier, or rollback repair |
| 6 | Running |
| 7 | Waiting for frame input |
| 8 | Rebinding an already running session |
| 9 | Ending |
| 10 | Failed |

Reason source 0 means no reason; 1 selects UrClient.error, 2 UrServices.failure,
3 desync (UE_DESYNC), and 4 session end result/code. These remain distinct code
namespaces. Missing seat mask uses bits 0–3 and is meaningful in phase 7.
Failures take priority over ending and normal phases. Phase 8 describes an
existing rebinding state; it does not add session-resume functionality.

Polling only observes state: it does not advance frames, consume input, or grant
simulation steps. Replies are polled, never unsolicited. Use a new transaction
tag for fresh status; retrying a tag returns its cached snapshot. Only one UART
transaction may be outstanding. Games that want to interleave status while
waiting should select explicit polling rather than deferred replies.

The table and settings live on the ESP. Existing game binaries, AVR UART buffers,
and RAM tile allocation are unchanged. Additional diagnostics counters were not
added; NET_STATUS and PEER_STATUS remain available.
