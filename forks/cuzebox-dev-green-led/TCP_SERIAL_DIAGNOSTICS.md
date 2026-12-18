# TCP Serial transport diagnostics

This CUzeBox revision instruments the raw TCP Serial path without changing the
AVR-visible UART protocol or baud timing.

## Automatic log files

Starting TCP Serial creates one CSV file in CUzeBox's current working directory:

```text
tcp-serial-server-34567-pid1234.csv
tcp-serial-client-34567-pid5678.csv
```

The process ID prevents two local CUzeBox instances from overwriting each
other. The log is buffered, snapshots are recorded every 250 ms, and it is
flushed every two seconds plus immediately on state changes, socket errors, and
service gaps over 250 ms. Gaps over 50 ms are recorded as `SERVICE_GAP` rows.
Use **FLUSH TCP LOG** before copying a log from a still-running instance.

## Live Serial window fields

The TCP Serial section now shows:

- AVR-to-backend and backend-to-AVR byte counts
- successful socket transmit and receive byte counts
- internal TX/RX queue occupancy and high-water marks
- operating-system socket RX bytes waiting
- send/receive would-block counts, error counts, and the last OS error codes
- maximum TCP service gap and counts of gaps over 50 ms and 250 ms
- time since the last socket TX/RX activity
- the exact CSV log filename

**RESET TCP STATS** clears counters without disconnecting. **FLUSH TCP LOG**
forces buffered rows to disk. The Serial window is enlarged to 760×560 so the
mode, state, counters, and log filename remain visible without horizontal
scrolling.

## Important distinctions

The counters isolate the stage where traffic stops:

1. `AVR TO LINK` grows but `SOCKET TX` does not: CUzeBox accepted UART bytes but
   its TCP send path is stalled.
2. `SOCKET RX` grows but `LINK TO AVR` does not: TCP received bytes, but the
   emulated UART is not delivering them to the AVR.
3. Both socket counters stop and the log records `RECV_ZERO`, `SEND_ERROR`, or
   `RECV_ERROR`: the TCP connection closed or failed.
4. Socket traffic stops without a socket error while `SERVICE MAX GAP` rises:
   CUzeBox stopped servicing the raw TCP route for a host scheduling interval.
5. `TXQ` or `RXQ` rises toward 4096: an internal CUzeBox queue is backing up.


## Recommended capture procedure

1. Rebuild and launch two copies from separate working directories if possible.
2. Choose **LOCAL SERVER** in one and **LOCAL CLIENT** in the other. The presets
   deliberately leave **AUTO RECONNECT** off.
3. Reproduce the run/stall or disconnect without restarting either TCP route.
4. Open the Serial window and press **FLUSH TCP LOG** in both instances, or use
   **DISCONNECT**/close CUzeBox to flush automatically.
5. Copy the server and client `tcp-serial-*.csv` files. They are created in the
   directory from which each CUzeBox process was launched.
6. Run the paired analyzer command below.

For the Catacombs test, keep the game-side EEPROM trace build enabled as well.
The EEPROM records identify what the AVR believed; the two CUzeBox CSV files
identify what happened between AVR UART, CUzeBox queues, and the operating-system
TCP sockets.

## Comparing two instances

After a failure, close or disconnect both instances so their logs are flushed,
then run:

```bash
python3 tools/analyze_tcp_serial_logs.py \
  tcp-serial-server-34567-pid1234.csv \
  tcp-serial-client-34567-pid5678.csv \
  -o tcp-serial-report.txt
```

The analyzer reports socket/AVR plateaus, state transitions, service gaps, and
the final events from both instances.

## Additional correction

`AUTO RECONNECT` is now respected on both roles. With it disabled, a closed
client remains disconnected and a server stops listening after its active peer
disconnects; either role requires an explicit Start/Connect. Previously the
client service loop immediately started another connection even when the
setting was off, while the server immediately returned to listening. Either
behavior could silently put the game protocol onto a fresh TCP stream after a
link failure. The **LOCAL SERVER** and **LOCAL CLIENT** presets
now disable automatic reconnect by default because a lockstep game cannot
safely continue on a fresh byte stream. A manual Start/Connect resets the
transport queues.
