# Time synchronization module

`time_sync.c` implements the retry/state policy from requirements 1.1–1.3.
Call `time_sync_init()` with platform callbacks and call `time_sync_step()`
immediately at startup, then again after the returned delay. The
`request_sync` callback must perform an NTP attempt and return only after it
has completed. `read_synchronized_time` must reject clocks that are not
confirmed synchronized by the host NTP service. Configure that service and
provide these callbacks as part of Raspberry Pi deployment. On Ubuntu Server
26.04 the host NTP service is chrony with NTS-authenticated sources; keep that
configuration (see the repository README, "Time synchronisation on the
Raspberry Pi"), because this module does not check whether the time is
plausible (`ntp_clock` only rejects times before 2026).

After three consecutive failures, `time_sync_step()` reports the unavailable
time condition through `send_unavailable_alert`, marks operation stopped, and
returns a 300-second retry delay. The gateway must not send a schedule, time,
or medication reminders while `operation_stopped` is true. A successful
attempt clears the stopped state and returns to a 3600-second interval.

Load the saved epoch using `time_sync_load_last_valid_time()` before the first
Telegram HTTPS request so the TLS integration can use it for certificate
validation before initial NTP synchronization. After each successful sync the
service retains the epoch; call `time_sync_save_last_valid_time()` during
graceful shutdown. File errors are returned to the caller.

File format (unchanged): one positive decimal number of seconds since
1970, followed by a newline, e.g. `1765180800\n`. Reading and writing use
`open()`/`read()`/`write()`/`close()` and the number is formatted and parsed
in the module, without `<stdio.h>` (MISRA C:2012 Rule 21.6). Accepted when
loading: 1 to 31 bytes of digits, optionally followed by exactly one
newline, value 1 to `INT64_MAX`; leading zeros are allowed. Rejected: an
empty file, zero, a sign, spaces, a second line, other characters and
values above `INT64_MAX`. Before the change, `strtoimax()` also accepted
leading spaces and a `+` sign; the gateway never wrote them, so existing
files stay readable. A new file is created with mode 600; an existing file
keeps its mode. `_POSIX_C_SOURCE` is set for `time_sync.c` in
`CMakeLists.txt` (`O_CLOEXEC`).

## Platform callbacks and thread (task 27, step 2; completes task 25)

`ntp_clock.c` provides the callbacks for the Raspberry Pi:

- `ntp_clock_request_sync()` returns 0: chrony synchronises continuously in
  the background, so an attempt is the check below.
- `ntp_clock_read_synchronized_time()` reads the kernel clock state with
  `ntp_adjtime()` (read only, `modes = 0`, nothing is changed) and
  `CLOCK_REALTIME`. It accepts the time only if the kernel state is not
  `TIME_ERROR`, `STA_UNSYNC` is cleared (chrony clears it once it has
  synchronised the clock), the maximum error is below 16 s (the kernel reports
  16 s while no NTP service has set the clock) and the time is not before
  2026-01-01. This is the same source that `timedatectl` shows as "System
  clock synchronized". `ntp_clock_evaluate()` holds the decision as a pure
  function for the host tests.

`time_service.c` runs the policy of `time_sync` in its own thread:

- `time_service_init()` loads the last valid time (a missing file only means
  that none was saved yet), `time_service_start()` starts the thread, which
  makes the first attempt at once and then waits the returned delay
  (60 min, 30 s or 5 min) on the monotonic clock, so an NTP correction does
  not change the wait.
- The last valid time is saved after every successful attempt (so it
  survives a power loss) and in `time_service_stop()`, which wakes the thread
  at once (Requirement 4.10).
- Other threads read the time only through `time_service_get_time()` (false
  while the time is not synchronised or operation is stopped: no schedule, no
  reminders, Requirement 1.2) and `time_service_get_certificate_time()` (for
  the Telegram certificate check). Both take the internal lock.
- The `send_unavailable_alert` callback is called with the lock held: it
  must only queue the Telegram warning and must not call `time_service`.

Deployment note: after a reboot chrony needs some seconds to synchronise. The
gateway sends the "no valid time" warning only after three failed attempts
30 s apart; start the gateway after `time-sync.target` (for example
`After=time-sync.target` and `Wants=time-sync.target` in its systemd unit), so
the warning only appears when there is really no time.
