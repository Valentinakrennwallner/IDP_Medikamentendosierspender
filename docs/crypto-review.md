# Cryptographic review package

Material for an independent review of the BLE secure channel between the
Raspberry Pi gateway and the ESP32 (Design Document, Chapter 6, Section 6.2,
Requirements 4.1-4.3, 4.7 and 4.9). The review has **not** taken place yet;
this file prepares it. State: repository on 2026-12-08.

## 1. Scope

| Item | File |
|---|---|
| Wire contract (normative) | `code/protocol/SECURE_CHANNEL.md` |
| Shared declarations | `code/protocol/include/secure_channel.h`, `code/protocol/include/ble_wire.h` |
| Client backend (Raspberry Pi, OpenSSL 3) | `code/raspberry-pi/src/secure_channel/secure_channel.c` |
| Server backend (ESP32, mbedTLS 3.6 in ESP-IDF) | `code/esp32/components/ble/secure_channel_mbedtls.c` |
| GATT transport and fragmentation (ESP32) | `code/esp32/components/ble/ble_secure_transport.c` |
| GATT transport and fragmentation (Pi) | `code/raspberry-pi/src/ble/bluez_central.c` |
| PSK commissioning and storage | `code/esp32/components/psk_commissioning/`, `code/esp32/components/persistence/`, `code/raspberry-pi/src/config/device_config.c` |
| Threat model | `docs/security/stride.tex` (Security Document, STRIDE) |

Out of scope: Telegram/HTTPS (libcurl with OpenSSL, Requirement 4.5/4.10),
NTP/NTS (chrony), BLE link-layer pairing (not used).

Documented deviation: the Design Document names mbedTLS for both devices;
the Raspberry Pi uses OpenSSL (`README.md`, file header of
`secure_channel.c`). Both backends implement the same wire contract; the
interoperability test (section 4) is the evidence.

## 2. Protocol summary

Roles: the Raspberry Pi is always the client (BLE central), the ESP32 the
server (BLE peripheral, one connection at a time). Both hold the same
32-byte pre-shared key (PSK).

Handshake (fixed sizes, no fragmentation, `MDP1` magic):

1. ClientHello (102 bytes): type 1, 32-byte random nonce, ephemeral P-256
   public key (65 bytes, uncompressed).
2. ServerHello (134 bytes): type 2, 32-byte nonce, ephemeral P-256 public
   key, `HMAC-SHA-256(PSK, "meddispenser-server-v1" || ClientHello ||
   ServerHello without MAC)`.
3. ClientFinish (37 bytes): type 3,
   `HMAC-SHA-256(PSK, "meddispenser-client-v1" || ClientHello ||
   ServerHello)`.

Key derivation: `HKDF-SHA-256(IKM = ECDH(P-256) shared secret, salt = PSK,
info = SHA-256(transcript))`, 40 bytes: AES-256-GCM key (32), client nonce
prefix (4), server nonce prefix (4). One key for both directions, separated
by the nonce prefix.

Records: 20-byte header (`MDP1`, version 1, message type, 2 reserved zero
bytes, 64-bit sequence number, 32-bit plaintext length) as AAD;
AES-256-GCM with nonce = direction prefix || sequence number (big-endian),
16-byte tag. Sequence numbers start at 1 per direction and must be strictly
increasing; at `UINT64_MAX` sending is refused. Any framing, tag or
sequence error closes the session (fail closed: the channel state becomes
failed and the BLE connection is dropped).

Above the channel: GATT fragments (8-byte header, at most 180 data bytes,
8192 bytes per message, 5 s reassembly timeout) and the application
payloads (STARTUP, heartbeat, acknowledgement, RESULT/FAULT with their own
8-bit report sequence number for duplicate detection after a reconnect,
DAY_END).

## 3. Mapping to the STRIDE threats

Threat IDs from `docs/security/stride.tex`, Table "Threats ordered by
risk". The status column there is not changed by this review package.

| Threat | Relevant mechanism | What the reviewer should confirm |
|---|---|---|
| S2 - impersonation / man in the middle | Mutual authentication by the two PSK HMACs over both ephemeral keys and nonces; session key bound to the transcript (HKDF info) | No unauthenticated value influences the key; labels prevent reflection of the server MAC as client MAC |
| S3 - guessing the PSK | 256-bit random PSK; the HMACs allow an offline test of a guessed PSK from one recorded handshake | Acceptable only for a high-entropy key; online attempts are not rate-limited (15 s handshake timeout per connection) |
| S1 - anonymous connection | Application data only after the handshake; handshake timeout 15 s | Nothing before ClientFinish is passed to the application |
| T1 - modification / injection | AES-GCM with the header as AAD; exact length and type checks | Header fields cannot be changed without tag failure; unknown types rejected |
| T2 - replay | Per-direction sequence numbers, strictly increasing; fresh key per connection (old-session frames fail the tag) | No nonce reuse under one key; replay across sessions impossible |
| I1 - metadata | Message type and length are in the clear (AAD) | Accepted residual risk; payloads are short and fixed size |
| I2, T6 - secrets in storage | PSK in ESP32 NVS (plain, no flash encryption, no secure boot); PSK in `device.json` mode 600 on the Pi | Residual risk accepted in the Security Document; see limitation L3 |
| D1 - occupying the connection | One central at a time; handshake timeout frees it after 15 s | Out of cryptographic scope, noted for completeness |
| E1 - memory error before authentication | Fixed-size handshake parsing, bounded transcript buffer (`append_transcript()`), fragment checks | Bounds of every parser reachable before authentication |

## 4. Test vectors and tests

There are **no fixed known-answer test vectors** (no recorded handshake with
fixed ephemeral keys and expected key/ciphertext). The randomness of the
ephemeral keys and nonces makes every run different. Evidence today:

| Test (CTest name) | File | What it shows |
|---|---|---|
| `secure_channel_interop_tests` | `code/raspberry-pi/test/secure_channel_interop_test.c` | OpenSSL client against the real mbedTLS server code (compiled on the host): handshake, round trip both ways, replay rejected, empty messages, wrong PSK rejected, tampered header/ciphertext/tag rejected, production pool size 1 |
| `secure_channel_tests` | `code/raspberry-pi/test/secure_channel_test.c` | OpenSSL against OpenSSL: the same cases plus the session pool |
| `loopback_tests` | `code/raspberry-pi/test/loopback_test.c` | Both backends inside the full gateway/ESP32 logic: new keys after a reconnect, a frame of the first session rejected by the second, wrong PSK -> no schedule |
| End-to-end test 2026-12-07 | `docs/tasklist.md`, task 27 | Real BLE link ESP32 <-> Raspberry Pi with the commissioned PSK |

The fixed PSK used in the interop test is
`112233445566778899AABBCCDDEEF00112233445566778899AABBCCDDEEFF102`
(hex) - a test value only, never commissioned.

Recommended (open): add a deterministic vector test - fixed ephemeral
private keys and nonces injected through a test-only random source
(`esp_fill_random` is already replaceable in the host build, see
`code/esp32/test/mocks/esp_random.h`), with the expected
ServerHello MAC, ClientFinish MAC, the 40 HKDF bytes and one protected
record, computed independently (e.g. with Python `cryptography`).

## 5. Known limitations (checked in the code, 2026-12-08)

- **L1 - forward secrecy: given, with conditions.** Checked: both sides
  generate a new P-256 key pair for every handshake
  (`EVP_PKEY_generate()` in `secure_channel_generate_key()` on the client;
  `mbedtls_ecp_gen_keypair()` in `make_keypair()` on the server) and the
  session key depends on the ECDH secret. Knowing the PSK later does not
  reveal recorded sessions. Conditions: the ephemeral private keys are not
  erased right after the key derivation but only when the channel is
  cleared (`secure_channel_clear()` on the Pi: `EVP_PKEY_free()` and
  `OPENSSL_cleanse()`; on the ESP32 `mbedtls_mpi_free()` and
  `mbedtls_platform_zeroize()`), i.e. at the end of the connection. A
  memory dump during a connection reveals that session. The derived key,
  shared secret and intermediate buffers are erased immediately.
- **L2 - PSK compromise allows active impersonation.** A party with the PSK
  can impersonate either device in future sessions (symmetric key, no
  device identity, key-compromise impersonation by design). The Pi
  additionally filters on the configured BLE address (Requirement 4.8),
  which is not a cryptographic control.
- **L3 - PSK commissioning and storage.** The PSK is entered over the USB
  serial console (`psk_commission()`, input masked, entered twice) and
  stored in NVS without flash encryption or secure boot
  (`CONFIG_FLASH_ENCRYPTION_ENABLED` and `CONFIG_SECURE_BOOT` not set). On
  the Pi it is in `device.json` (mode 600, owner checked). The key quality
  is only checked against obviously non-random values
  (`persistence_psk_is_acceptable()`); the use of `openssl rand -hex 32`
  is organisational (threat S3). There is no key rotation procedure other
  than recommissioning both devices.
- **L4 - offline guessing.** The plain handshake allows an offline test of
  a guessed PSK (S3). Safe only with a random 256-bit key; a
  password-derived PSK would be weak (no PAKE, no key stretching).
- **L5 - no rate limit.** Failed handshakes are not counted; each attempt
  costs the attacker one BLE connection and up to 15 s.
- **L6 - session lifetime.** No rekeying within a connection; a connection
  can last a whole day. The 64-bit sequence number cannot wrap in practice
  (heartbeat every 30 s); at `UINT64_MAX` the sender refuses.
- **L7 - one key for both directions.** Direction separation depends on the
  distinct 4-byte nonce prefixes from HKDF; if both prefixes were equal
  (probability 2^-32 per session), the two directions would reuse nonces
  for equal sequence numbers. The code does not check that the prefixes
  differ. Reviewer to assess; a cheap fix would be to abort the handshake
  on equal prefixes or to derive separate keys per direction.
- **L8 - peer public key validation.** The ESP32 checks the client key with
  `mbedtls_ecp_check_pubkey()`. The Pi imports the server key with
  `EVP_PKEY_fromdata()`; OpenSSL rejects points not on the curve when the
  encoded point is decoded, but there is no explicit
  `EVP_PKEY_public_check()`. Reviewer to confirm.
- **L9 - metadata.** Message types and lengths are visible (I1).
- **L10 - random number generators.** ESP32: `esp_fill_random()` (hardware
  RNG; true randomness only with the radio enabled, which is the case while
  BLE is running). Pi: `RAND_bytes()`.
- **L11 - project-specific protocol.** Not TLS or Noise; designed for this
  project. Not production-certified (`code/esp32/components/secure_channel/README.md`).
- **L12 - no known-answer test vectors.** The tests (section 4) show that
  the two backends agree with each other and reject tampering, replay and a
  wrong PSK, but no test compares the HMACs, the HKDF output or a protected
  record with values computed independently. A mistake made the same way in
  both backends (for example a wrong transcript order) would not be found.
  A deterministic vector test is recommended (section 4).

Summary of the findings from the code check (no protocol code was changed
for this package): ephemeral private keys erased only at the end of the
connection (L1), nonce prefixes not checked for equality (L7), no explicit
validation of the ESP32 public key on the Raspberry Pi (L8), PSK stored
unencrypted in the ESP32 flash (L3), no known-answer test vectors (L12).

## 6. Reviewer checklist

Protocol design:

- [ ] Handshake gives mutual authentication under the PSK (no reflection,
      no unknown-key-share between the two roles).
- [ ] Session key binds the full transcript (both nonces, both public keys,
      both MACs).
- [ ] Forward secrecy as described in L1 is acceptable; decide whether the
      ephemeral keys should be erased right after the derivation.
- [ ] Nonce construction is unique per key (L7: equal prefixes).
- [ ] AAD covers all header fields; length and type checks are exact.
- [ ] Replay protection: strictly increasing per direction, fresh key per
      connection.
- [ ] Failure handling: every error ends the session, no oracle (same
      reaction to MAC, tag, framing and sequence errors).

Implementation (both backends):

- [ ] MAC comparison in constant time (`CRYPTO_memcmp()` on the Pi,
      `constant_time_equal()` on the ESP32).
- [ ] Peer public key validated (L8).
- [ ] Secrets erased (`OPENSSL_cleanse()`, `mbedtls_platform_zeroize()`),
      including plaintext buffers on a tag failure.
- [ ] Bounds of all parsers before authentication (handshake, transcript,
      fragments; threat E1).
- [ ] Return values of all crypto library calls checked.
- [ ] RNG use (L10) and seeding.
- [ ] No secrets in logs (Requirement 4.4; logging filter in
      `code/raspberry-pi/src/logging/` and `code/esp32/components/app_log/`).

Key management:

- [ ] PSK commissioning procedure (L3) and quality check.
- [ ] Storage protection of the PSK on both devices (I2, T6); decide on
      NVS/flash encryption.
- [ ] Recommissioning / key change procedure.

Tests:

- [ ] Interoperability, tampering, replay and wrong-PSK tests (section 4)
      are sufficient; add deterministic vectors (recommended).
- [ ] Hardware items A2, A3, A8 and A9 of `docs/hardware-test-plan.md`.

## 7. Review record

To be filled in by the reviewer: name, date, version (commit) reviewed,
findings with severity, and decisions. Findings change the code or the
repository documents; the Design Document stays unchanged, deviations are
documented as in the rest of the repository.
