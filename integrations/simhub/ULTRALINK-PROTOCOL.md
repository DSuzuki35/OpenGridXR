# Artemis UltraLink bridge protocol

The bridge reads GSI Companion's public SimHub properties and sends a separate snapshot alongside the existing `OVRLED02` RGB packets. Both use UDP `127.0.0.1:29543`; no hardware write or firmware modification is involved.

## Property source

Prefix: `SimOsCompanionDeviceExtension.simOS.UL.`

- `MasterEnabled` and `EncoderCount` establish availability; Artemis requires three encoders.
- `Encoder1.` through `Encoder3.` provide `Enabled`, one-based `ModeIndex`, `ModeCount`, `ModeName`, and `Mode1Name` through `Mode8Name`.
- `ModeName` overrides the saved name of the selected mode. A second mode/count/enabled read prevents a mode transition from attaching the previous mode's value to the next mode.
- Saved names are refreshed once per second and when the mode count changes. Current mode and current name are sampled at most 20 Hz.
- Optional values come only from the user's explicit 3 × 8 property paths. Strings, finite numbers and booleans are accepted; missing or unsupported values are blank. Values are blank while `GameData.GameRunning` is false.

Companion does not expose a selected-device identity in these properties. Users must select Artemis in Companion. Three encoders alone cannot prove the identity. It also does not publish custom firmware UltraLink ring colors here. Host RGB frames and selected-mode indication are separate sources, not a claimed hardware-exact capture of firmware effects.

## Wire layout

All integer fields are little-endian. Every packet is exactly **1704 bytes**, consisting of a 24-byte header and three 560-byte encoder records. All reserved bytes and unused text capacity must be zero.

| Header offset | Type | Meaning |
| --- | --- | --- |
| 0 | 8 ASCII bytes | `OGULNK01` |
| 8 | uint32 | Sequence, wrapping modulo 2³² |
| 12 | uint32 | Model ID: 7 (Artemis) |
| 16 | uint32 | Availability: 0 or 1; other bits rejected |
| 20 | uint32 | Encoder record count: 3 |

Encoder records start at `24 + encoderIndex * 560`, with indices 0 = left, 1 = center, 2 = right.

| Record offset | Type | Meaning |
| --- | --- | --- |
| 0 | byte | Enabled: 0 or 1 |
| 1 | byte | One-based active mode, 1 through count |
| 2 | byte | Mode count, 1 through 8 |
| 3 | byte | Value length in UTF-8 bytes, 0 through 32 |
| 4 | 4 bytes | Reserved, zero |
| 8 | 32 bytes | Optional value UTF-8, padded with zero |
| 40 | 8 × 65 bytes | Mode names; each slot has a one-byte UTF-8 length (0 through 64), then 64 bytes of text/zero padding |

Disabled records are entirely zero. An unavailable packet has three zero records. Names beyond the mode count are empty. Text is valid UTF-8 without control characters; truncation preserves complete Unicode scalars. No terminator is part of the text length.

## Delivery and freshness

The producer checks at most 20 Hz and sends only changed payloads plus a one-second heartbeat. It has a dedicated latest-packet slot, so RGB traffic cannot evict text and no queue grows during backpressure. Failed sends can recover on a later update or heartbeat.

The desktop receiver rejects duplicates and backward sequences until its previous state expires after 2.5 seconds; then it accepts a restarted producer's sequence. Explicit unavailable/disabled updates clear the corresponding state immediately. Local host commands carry text as lowercase UTF-8 hex to avoid escaping ambiguity, with a 400 ms keepalive and a separate native 1.5-second expiry. This text channel never manufactures RGB frames.

`scripts/build-simhub-lights.ps1` runs core packet/source/rate tests and builds against the installed SimHub SDK. It does not install or restart SimHub.
