# BLE component

This transport implements the Bluetooth communication module described in
the Design Document, Chapter 2, Section 2.1. Its connection recovery and
heartbeat behavior support Chapter 6, Section 6.1, Requirements 3.1-3.4;
its authenticated key exchange, encryption, replay protection, provisioned
key, and single-central policy support Chapter 6, Section 6.2,
Requirements 4.1-4.3 and 4.7-4.9. Application startup, schedule evaluation,
and key provisioning remain the responsibility of the application.

The `heartbeat_client` component provides transport-independent timing for
the ESP32 NimBLE connection lifecycle. Call `heartbeat_client_on_connected()`
after the authenticated session is ready, pass authenticated and
non-replayed acknowledgements to `heartbeat_client_on_acknowledgement()`, and
poll `heartbeat_client_tick()` using a monotonic millisecond clock. The
callbacks send an authenticated heartbeat every 30 seconds, disconnect and
enter autonomous operation after two minutes without an acknowledgement, and
attempt reconnection every five seconds. Call
`heartbeat_client_on_disconnected()` on a BLE stack disconnect; after a
successful reconnection, perform the buffered-result delivery and current-time
transfer before starting the new heartbeat interval. If the send callback
returns `HEARTBEAT_SEND_BUSY` (transport busy, nothing sent), the heartbeat is
not counted and is retried at the next tick; any other non-zero result drops
the connection. Since task 19 it is used through `components/link_supervisor`
in the BLE thread (`main/app_ble.c`).

`ble_secure_transport_start()` starts a NimBLE peripheral only after the
application explicitly supplies its commissioned 32-byte PSK. It advertises
the shared service/characteristic, permits one central, requires notification
subscription and a negotiated MTU large enough for 180-byte fragments, and
closes the connection on malformed, out-of-order, timed-out, replayed, or
unauthenticated input. The transport rejects an all-zero PSK and disconnects
if the secure-channel handshake does not finish within 15 seconds.

### Transport interface (task 18, step A)

| Function | Task | Purpose |
|---|---|---|
| `ble_secure_transport_start(psk, on_message, on_event, context)` | `app_main` | start with the key from `persistence_psk_load()`; the caller erases its copy afterwards |
| `ble_secure_transport_send()` | NimBLE host task only (callbacks) | seal and notify one message |
| `ble_secure_transport_send_from_task()` | any other task | copy the message (at most 64 bytes), let the host task send it, wait at most `timeout_ms` |
| `ble_secure_transport_close(timeout_ms)` | any task (day end) | stop advertising for good, terminate the link, erase session and PSK, wait for the link to go down |
| `ble_secure_transport_disconnect(timeout_ms)` | any task (task 18, step C) | terminate the current link and erase the session, but keep advertising so that the central can reconnect (e.g. after a missing or invalid STARTUP) |
| `ble_secure_transport_is_established()` | any task | 1 while an authenticated session exists |

- **Start order:** argument and key checks, request semaphores and timers,
  `nimble_port_init()` (checked; it creates the NimBLE host lock), then the
  calls that need the host (`ble_att_set_preferred_mtu()`, GATT services,
  request event), and `nimble_port_freertos_init()` last. Every failure
  after `nimble_port_init()` deinitialises NimBLE, deletes the timers and
  erases the stored key. (The first hardware start crashed with
  LoadProhibited in `ble_hs_lock()` because the preferred MTU was set
  before `nimble_port_init()`.)
- **Events** (`on_event`, NimBLE host task, keep short):
  `BLE_SECURE_EVENT_ESTABLISHED` after the PSK-authenticated handshake,
  `BLE_SECURE_EVENT_DISCONNECTED` when an authenticated session ends (by
  either side, also through `close`).
- **Results:** `BLE_SECURE_TRANSPORT_OK`; `..._BUSY` = nothing sent,
  connection kept (a message is still being transmitted, NimBLE has no
  buffer free, or the host task did not answer in time), retry later;
  `..._ERROR` = no authenticated connection or invalid argument, or the
  connection was closed after an encryption or transport failure. A busy
  first fragment no longer closes the connection; the used secure-channel
  sequence number leaves a gap, which the receiver accepts (strictly
  increasing numbers).
- **Sending from other tasks:** the request is handed to the host task as a
  NimBLE event (`ble_npl_eventq_put()` on the default queue). Only one
  request is in flight; the host task frees the slot after it has run the
  request, and a request id keeps a late result after a timeout from being
  taken for the next request. All connection and session state is owned by
  the host task; other tasks only read flags behind a spinlock.
- **Close:** after `ble_secure_transport_close()` advertising is never
  restarted (also not after the DISCONNECT event), a new connection is
  rejected, and the stored PSK is erased. Only the reset button (EN) starts
  BLE again (Requirement 1.7).
- **Log** (through `components/app_log`, task 5): own BLE address and address type once the host is synchronised
  (`BLE address XX:XX:XX:XX:XX:XX (public)`, needed for `device_address` in
  the Raspberry Pi configuration; not secret), central connected, link
  closed with reason, handshake timeout, MTU too small, notifications
  disabled by the central (not when NimBLE ends the subscription because the
  link ends, `BLE_GAP_SUBSCRIBE_REASON_TERM`), and the unused NimBLE host
  stack after each handshake step. Never
  the PSK, keys or message contents.

### Deviations from the Design Document

- **Priority of the NimBLE host task:** ESP-IDF v5.5.6 creates the host task
  with the fixed priority `configMAX_PRIORITIES - 4` (21,
  `nimble_port_freertos.c`); it is not configurable. Table 2 (Chapter 2,
  Section 2.3) gives "medium" for Bluetooth communication. The host task
  only runs short GATT/GAP callbacks and the handshake; the application
  logic of the BLE thread (task 18, step C) runs in its own task with
  priority 4 ("medium").
- **Function names (names only, behaviour as specified):** Chapter 2,
  Section 2.1 names `bt_send()` and `bt_receive()`. On the ESP32, sending is
  `ble_secure_transport_send()` (and `ble_secure_transport_send_from_task()`
  from application tasks); there is no receive function, received and
  decrypted messages are delivered to the `on_message` callback given to
  `ble_secure_transport_start()`. The functions were not renamed.
- **mbedTLS ECDH call:** Chapter 2, Section 2.2 names
  `mbedtls_ecdh_calc_secret()`. `secure_channel_mbedtls.c` computes the
  shared secret with `mbedtls_ecdh_compute_shared()` (after
  `mbedtls_ecp_check_pubkey()` on the peer key), the lower-level function of
  the same mbedTLS ECDH module that works directly on the group, the own
  private key and the peer point. The result (the P-256 shared secret) is
  the same; only the function name differs. The GCM and HKDF calls are the
  ones named in the Design Document.
- **Host task stack:** 6144 bytes instead of the default 4096
  (`CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` in `sdkconfig.defaults` and
  `sdkconfig`), because the ECDHE/PSK handshake runs in this task. The
  unused reserve is logged and checked in the hardware test.

The mbedTLS backend implements the shared P-256 ECDHE/PSK handshake,
HKDF-SHA-256 derivation, and AES-256-GCM framing in
`secure_channel_mbedtls.c`.

ESP-IDF mbedTLS configuration it needs (`sdkconfig.defaults`):
`CONFIG_MBEDTLS_HKDF_C=y` (off by default in ESP-IDF v5.5; without it the
link fails with `undefined reference to mbedtls_hkdf`), and
`CONFIG_MBEDTLS_ECP_C`, `CONFIG_MBEDTLS_ECDH_C`,
`CONFIG_MBEDTLS_ECP_DP_SECP256R1_ENABLED`, `CONFIG_MBEDTLS_AES_C` and
`CONFIG_MBEDTLS_GCM_C` (on by default, listed so they are not switched off
unnoticed). SHA-256 and the MD/HMAC wrappers are always enabled by ESP-IDF
(`mbedtls/esp_config.h`). `sdkconfig` is not tracked: an existing local
`sdkconfig` keeps its old values, so set the option with `idf.py menuconfig`
or delete `sdkconfig` to regenerate it from the defaults. The commissioned key is loaded with
`persistence_psk_load()` (`components/persistence`, task 17); it is written
only on `PERSISTENCE_OK` and zeroed otherwise. Start the transport only with
a key from that loader (fail closed: without `PERSISTENCE_OK` BLE stays
disabled); do not embed a default key. Without a valid key, the serial
commissioning `psk_commission()` (`components/psk_commissioning`) stores
one. `app_main()` loads the key after the calibration and starts the transport
only on `PERSISTENCE_OK`; otherwise the red LED flashes and `psk_commission()`
runs, followed by a restart (task 18, step A). The application BLE thread
`main/app_ble.c` (task 18, steps B and C) owns the callbacks: STARTUP is
passed to `components/startup_session`, ACKNOWLEDGEMENT is accepted (for
the heartbeat of task 19), any other application message is rejected, which
closes the connection.
Heartbeat scheduling remains transport-independent and is not wired to the
transport until the application provides monotonic-clock and autonomous-mode
callbacks (task 19).

The shared `startup_protocol` ESP-IDF component provides the startup
schedule/time decoder. In the authenticated-message callback, pass a
`SECURE_CHANNEL_MESSAGE_STARTUP` plaintext to
`ble_startup_receiver_accept_authenticated_payload()` and use the returned
schedule and Unix time only when that function succeeds. The callback receives
plaintext only after secure-channel authentication and replay checks.
The callback must return nonzero for unknown or malformed application
messages, which closes the connection.

The same component also provides the result (type 4) and fault (type 6)
encoders in `report_message.h` (format in `code/protocol/SECURE_CHANNEL.md`).
The report sequence counter and the result buffer of autonomous mode are in
`components/report_buffer` (task 15). The transport still has to provide its
send function (`report_buffer_send_fn`, wrapping
`ble_secure_transport_send()`) and call `report_buffer_service_flush()` after
every (re)connect and when new reports wait while connected (tasks 18, 19).
