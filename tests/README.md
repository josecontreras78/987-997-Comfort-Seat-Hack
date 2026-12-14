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
| INIT-01 | Installation or initial start failure halts startup without sending. Uninstall only if installation succeeded. | install_failure, start_failure |
| BUS-01 | Once status is unreadable or bus-off is detected, suspend new submissions. Poll health every 1,000 ms. A failed first submission in a reporting interval triggers an immediate check. | status_failure, bus_off, silent_bus_off |
| BUS-02 | Initiate recovery on bus-off, wait during recovery, restart only when stopped. Retry failed recovery or restart on a later health check without reinstalling the driver. | bus_off, recovery_retry, restart_retry |
| TX-01 | After a queue error with the bus running, set that frame's retry deadline to the loop timestamp plus 5 ms. Summarize failed submissions once per nonempty reporting interval. | enqueue_failure |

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
