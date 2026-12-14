# Seat controller regression tests

From the repository root, run `sh tests/run.sh`. Requires a POSIX shell and a C++11 compiler (Apple Command Line Tools or GCC). Set CXX to select a compiler. A nonzero exit indicates a failure.

The runner compiles the real seat_manual_control.ino with fake Arduino and TWAI interfaces. Each case gets a fresh process, simulated clock and recorded transmit attempts. The runner uses a temporary build directory and never opens a serial port. Run it before each change and before merging. Also compile the actual board target in Arduino IDE after firmware edits.

## Current invariants

These describe this firmware revision. They do not establish Porsche's minimum wake-up requirements.

| ID | Expected behavior | Cases |
|---|---|---|
| CAN-01 | Request normal mode at 100 kbit/s with TX GPIO21 and RX GPIO18. Only standard data frames are scheduled. | frames, cadence |
| CAN-02 | From schedule initialization, queue 0x165 with one byte 02 immediately and every 60,000 ms. Queue 0x325 with eight zero bytes first at 100 ms and every 100 ms thereafter. When both are due, attempt 0x165 first. | frames, cadence |
| TIME-01 | With successful submissions, cross a 32-bit millisecond wrap without missing or duplicating a scheduled attempt. After a late loop, attempt each due ID at most once, skipping missed slots. | rollover, late |
| INIT-01 | Installation or initial start failure stops TX while leaving USB diagnostics available. Uninstall only if installation succeeded. | install_failure, start_failure |
| BUS-01 | Once status is unreadable or bus-off is detected, suspend new submissions. Poll health every 1,000 ms. A failed first submission in a reporting interval triggers an immediate check. | status_failure, bus_off, silent_bus_off |
| BUS-02 | Initiate recovery on bus-off, wait during recovery, restart only when stopped. Retry failed recovery or restart on a later health check without reinstalling the driver. | bus_off, recovery_retry, restart_retry |
| TX-01 | After a queue error with the bus running, set that frame's retry deadline to the loop timestamp plus 5 ms. Offer one best-effort summary per nonempty reporting interval when the console is idle. | enqueue_failure |

## Known limits and proposed requirements

- The fake driver returns immediately. Real submissions can block for up to the configured tick timeout. The 5 ms deadline can already have passed on return. A successful retry also shifts the periodic schedule. Decide whether to preserve the original phase and enforce a minimum delay from return before changing this behavior.
- The signed deadline comparison assumes lateness below 2^31 ms (about 24.9 days). Define resynchronization after long suspension and a bounded skip calculation before long-duration service.
- For diagnostics, USB disconnected, a slow reader, malformed input or excessive input must not stall scheduling. Read-only commands must never change CAN configuration or enqueue extra frames. Track enqueue failures separately from confirmed transmissions, bus-off events and dropped receive frames.
- Future passive recording must start in listen-only mode with periodic TX disabled. Verify with a second instrument before vehicle use. The current sketch actively transmits.
- For the 996 retrofit, preserve manual mirror adjustment with adapter electronics powered down. Require reversible installation without cutting or repinning the car. Validate separately on the target vehicle.

## Bench acceptance still required

1. Build for the exact Nano ESP32 board and record board package version, firmware revision and resource usage. Verify boot with and without a USB terminal.
2. Use an isolated test bus with a compatible transceiver and acknowledging peer. Independently capture at least three 0x165 periods. Check payloads, cadence, jitter and extra frames. A queue success alone cannot prove delivery.
3. Exercise bus-off and reconnection on the bench. Verify restart, absence of catch-up bursts and continued operation over repeated cycles.
4. Establish acceptable timing tolerance, maximum recovery time, sleep current and the shortest reliable wake-up sequence from measurements. Do not infer those values from the host tests.

## USB bench diagnostics (0.2.0-dev)

This sketch actively transmits. Start with the board on USB alone. Open Serial Monitor at 115200 with Newline, CR or Both. Send one lowercase command at a time and wait for its reply. Start with `help`, `status`, `can`, then compare two `stats` samples. A missing transceiver or peer can cause errors. Controller health alone cannot verify seat operation.

| Command | Result |
|---|---|
| help | List commands |
| status, health | Same local check. OK requires a running controller, enabled scheduler and zero current TX/RX error counters. WARN indicates nonzero counters. FAULT indicates paused scheduling or a non-running controller. Initialization and status failures report errors explicitly. |
| can | Driver state, transmit and receive error counters, pending queues and lifetime bus error count |
| stats | Interval metrics since boot or last successful reset |
| resetstats | Reset software totals and take a new driver baseline. Leave schedule, recovery, pending queues, error summaries and hardware counters intact. |
| config | Mode, bitrate, GPIOs and frame periods |
| uptime | Milliseconds extended across clock wrap |
| version | Firmware label and compile date/time |

### Measurement limits

- TX attempts equal queued plus rejected submissions modulo 2^32. TX success alerts can coalesce. They count observations, not individual deliveries. TX failures come from the driver. An ACK does not identify a specific recipient.
- RX received counts dequeued frames. Payloads are discarded. Missed frames and FIFO overruns are separate driver counters. Events pending at reset count when observed. Interval counters wrap at 32 bits.
- Bus-off counts distinct observed episodes. Recovery attempts count initiation calls including retries. Recovered counts successful restarts following bus-off. Maximum lateness is measured at submission relative to the current deadline, including retry deadlines.
- The single console writer processes at most 32 input bytes and 64 output bytes per loop, after scheduled work. Lines over 31 bytes or containing nonprintable data are rejected through the next delimiter. Flooding may lose input. Each loop drains up to eight CAN frames without waiting. Define SEAT_DIAGNOSTICS=0 at compile time to omit the console, RX drain and success alerts.

### Regression and bench checks

- `commands`, `statistics`, `bad_input`, `backpressure`, `offline` and `console_fault` exercise commands, partial writes, counter isolation and scheduling. Startup and recovery cases also cover failure reporting.
- On hardware, repeat the isolated bus test above with USB absent, connected, flooded and stalled. Compare timing with diagnostics disabled. Verify no extra frames, compare counters against an independent analyzer, and confirm recovery during a stalled read. These measurements remain pending.
