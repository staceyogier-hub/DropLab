# ADIS ADR — LoRa control protocol

The Sync Master and the ADR nodes share a 915 MHz LoRa link that carries **control
frames only** — arm / trigger / sync / ping / disarm and the ping reply. **Sensor
data is never transmitted** (firmware Rule 1). This document is the byte-for-byte
specification of that link, the sequence-number rules, the transmit-inhibit
behaviour, the spectrum budget, and the roll-call.

Authoritative source files:

| Concern | File |
|---|---|
| Wire layout, CRC, (de)serialise | `include/core/control_packet.h`, `src/core/control_packet.cpp` |
| Link logic (dedup, roll-call, gating, node TX inhibit) | `include/core/radio_link.h`, `src/core/radio_link.cpp` |
| Airtime formula | `include/core/lora_airtime.h` |
| Radio parameters (freq/BW/SF/power/…) | `include/config.h` (`kLora*`) |
| Golden vectors / safety tests | `test/test_golden_vectors`, `test/test_radio_safety`, `test/test_spectrum`, `test/test_radio`, `test/test_syncmaster` |

> **Reconstruction note (Rule 10).** The 14-byte command layout is reconstructed
> from the lost `SyncMaster.ino`. It is fixed in `control_packet.h` and must be
> reconciled byte-for-byte, **both ends together**, if the original is restored.
> The 22-byte reply (0xAE) is new to this firmware (the reference had no receive
> path). All radio parameters are **UNCONFIRMED - ACMA LIPD** until checked against
> the current determination and any Defence frequency clearance.

---

## 1. Byte order and CRC

* All multi-byte integer fields are **little-endian** (low byte first).
* `epoch` is an **IEEE-754 binary64 (double)**, 8 bytes, little-endian.
* The frame check is **CRC-16/CCITT-FALSE**: polynomial `0x1021`, init `0xFFFF`,
  **no** input/output reflection, **no** final XOR. `crc("123456789") == 0x29B1`.
  (`crc16()` in `control_packet.cpp:53`.)
* The CRC is stored **little-endian** in the **last two bytes** of each frame,
  computed over **every byte before it**: command CRC in bytes `[12,14)` over
  `[0,12)`; reply CRC in bytes `[20,22)` over `[0,20)`.

Both ends use the one codec (`control::encode`/`decode`, `encodeReply`/
`decodeReply`), so they cannot disagree on byte order; the golden-vector tests
(§6) pin the exact bytes so a one-sided edit fails CI.

---

## 2. Command frame (Sync Master → node), 14 bytes, magic `0xAD`

| Off | Size | Field | Notes |
|----:|-----:|-------|-------|
| 0 | 1 | `magic` | `0xAD` |
| 1 | 1 | `command` | ASCII byte, see table below |
| 2 | 2 | `sequence` | `uint16` LE, rolling counter on the master |
| 4 | 8 | `epoch` | `double` LE, master UTC seconds at transmit (stamped as late as possible before the send) |
| 12 | 2 | `crc16` | `uint16` LE, CRC-16/CCITT-FALSE over bytes `[0,12)` |

### Command bytes

| Byte | ASCII | Command | Meaning | Gated by UTC? |
|------|-------|---------|---------|---------------|
| `0x41` | `A` | Arm | Open a fresh log file, roll pre-trigger history, wait for a trigger | **Yes** |
| `0x54` | `T` | Trigger | Radio trigger — flush history, start logging (Rule 7) | **Yes** |
| `0x53` | `S` | Sync | 1 Hz beacon; disciplines the node timebase to master UTC (Rule 6) | **Yes** |
| `0x50` | `P` | Ping | Roll-call request; each node replies in its slot | No |
| `0x44` | `D` | Disarm | Stop/stand down cleanly (always honoured) | No |

"Gated by UTC" means the **master refuses to build** the frame until its own time
is valid (`MasterLink::build`, `radio_link.cpp:49`): no beacon and no arm/trigger
without a valid clock. Ping and disarm are always allowed (roll-call, and a safe
stop even with no time). Any decoded byte that is **not** one of the five above is
rejected (`isCommand()`, `control_packet.h:64`).

---

## 3. Node reply frame (node → Sync Master), 22 bytes, magic `0xAE`

Housekeeping telemetry for the roll-call — identity + health, **not** airdrop
sensor data (Rule 1). Its magic differs from the command magic so a reply can
never be actioned as a command and vice-versa (checked by
`test_command_and_reply_do_not_cross_decode`).

| Off | Size | Field | Type / units | Notes |
|----:|-----:|-------|--------------|-------|
| 0 | 1 | `magic` | `0xAE` | |
| 1 | 8 | `node_id` | 8 ASCII chars | zero-padded, **not** NUL-terminated on the wire |
| 9 | 1 | `state` | `uint8` | `NodeState` (0 Config, 1 Idle, 2 Armed, 3 Logging, 4 Post, 5 Offload) |
| 10 | 1 | `battery_dV` | `uint8`, 0.1 V | pack voltage × 10 (e.g. 39 → 3.9 V) |
| 11 | 1 | `time_source` | `uint8` | `Timebase::Source` / quality 0..3 |
| 12 | 4 | `time_err_us` | `uint32` LE, µs | estimated timebase error |
| 16 | 4 | `overrun_count` | `uint32` LE | dropped samples, never hidden (Rule 4) |
| 20 | 2 | `crc16` | `uint16` LE | CRC-16/CCITT-FALSE over bytes `[0,20)` |

---

## 4. Sequence numbers, repeats, replay

* The master keeps **one monotonic 16-bit counter**. `nextSequence()` pre-increments,
  so the **first command is sequence 1** (`radio_link.h:71`).
* A command sent several times (ARM/TRIGGER/DISARM are sent `kCommandRepeats = 3`
  times) is **built once** with a single sequence and the identical bytes are
  transmitted N times, so one lost packet does not matter.
* The node accepts a command only if it is well-formed (magic + CRC) **and** its
  sequence is **strictly newer** than the last accepted one. The comparison is a
  **signed 16-bit difference**, so it wraps correctly:
  `diff = (int16_t)(incoming − last); accept iff diff > 0` (`radio_link.cpp:33`).

  * **Wrap 65535 → 0:** after accepting `65535`, an incoming `0` gives
    `(int16_t)(0 − 65535) = +1 > 0` → **accepted**. The counter rolls over cleanly;
    there is no special-case code and no "stuck at 65535".
  * **Repeated sequence** (the master's 3× repeats, or a re-heard packet):
    `diff == 0` → **ignored**. The node acts on the first copy only.
  * **Out-of-order / stale / replayed** (an older sequence arrives later):
    `diff < 0` → **ignored**. A captured-and-replayed old ARM cannot re-arm the
    node (`test_replayed_arm_is_ignored`).

  The first ever frame (no history) is accepted on magic + CRC alone, then seeds
  the counter.

* A node that **hears nothing** makes no state change from the radio at all: it
  keeps its state and keeps logging; only its own trigger/post-window timers and
  local conditions (battery/sensor/card) move it
  (`test_node_hears_nothing_keeps_state_and_keeps_logging`).

---

## 5. Transmit inhibit (safety — silent in / near aircraft)

### Master
Boots **RADIO OFF** (`MasterController::bootSafe`, `master_app.cpp:22`), including
after a watchdog reboot, so it never resumes transmitting on its own; the operator
types `radio on` (or a both-button hold). Every master transmission is built in
the single choke `MasterLink::build` (`radio_link.cpp:49`), which returns 0 (emits
nothing) while inhibited.

### Node
The node's transmitter is **INHIBITED at power-up** and the inhibit is **persisted
in EEPROM**, so a watchdog restart does not clear it (`src/main.cpp`,
`PersistState.tx_inhibit`, default 1). While inhibited the node **still receives**
every command — it just does not transmit.

* **Single choke:** every node transmission passes through `NodeLink::transmit()`
  (`radio_link.h`), which checks the inhibit flag and hands bytes to the radio HAL
  (`hal::IRadio::send`) **only when not inhibited**. The node's one send site,
  `serviceReplyQueue()` in `src/main.cpp`, calls it; nothing else transmits.
* **Lift policy:** the node lifts its own inhibit (and persists the change) the
  first time it **receives a valid master command** — evidence that the master's
  radio is on, i.e. the operator is clear of the aircraft (`handleRadio`,
  `src/main.cpp`). A node powered up in/near the aircraft, where the master is
  RADIO OFF and therefore silent, hears nothing and **stays silent**.
* **Proof:** `test_node_transmitter_inhibited_by_default_no_hal_send` and
  `test_node_single_transmit_choke_and_receive_while_inhibited` show that while
  inhibited **no byte reaches the radio HAL**, that receive still works, and that
  enabling lets exactly the built frame through unchanged.

---

## 6. Golden vectors (fixed wire bytes)

Typed by hand in `test/test_golden_vectors`, verified both to be produced by the
master encoder and to parse back on the node. Epoch `1796900000.123456`
(double LE `B4 E6 07 28 A1 C6 DA 41`).

```
ARM   seq=0x1234 : AD 41 34 12 B4 E6 07 28 A1 C6 DA 41 E8 39   (crc 0x39E8)
TRIG  seq=0x1235 : AD 54 35 12 B4 E6 07 28 A1 C6 DA 41 9E 8A   (crc 0x8A9E)
SYNC  seq=0x1236 : AD 53 36 12 B4 E6 07 28 A1 C6 DA 41 EC 12   (crc 0x12EC)
REPLY "ADR-07"   : AE 41 44 52 2D 30 37 00 00 03 27 03 D2 04 00 00 00 00 01 00 5E A5   (crc 0xA55E)
                   └mg┘ └── node_id 8B ──┘ st bV ts └err LE┘ └ovr LE ┘ └crc┘
                   reply: state=3 (Logging), battery_dV=0x27=39 (3.9 V),
                   time_source=3, time_err_us=1234, overrun_count=65536
```

> The `ADR-07` above is an illustrative `node_id` chosen to pin the wire bytes of
> the reply **frame encoding** (`buildReply`); it is **not** a roster entry, and the
> encoding is independent of the transmit decision. A real node only *transmits* a
> reply when its id is a roster entry (§9, `rollCallReplyPlan`), so it would never
> actually send a frame carrying `ADR-07`. The live roll-call
> (`config::kExpectedNodeIds`) is `PLT-FL/FR/RL/RR`, `LOAD-FL/FR/RL/RR`, `LOAD-CT`,
> `CANOPY`, `EXTRACT`, `TENSION`.

---

## 7. Spectrum budget

Configured values live in `include/config.h` (`kLora*`), each marked
**UNCONFIRMED - ACMA LIPD**. Figures below are computed by `test_spectrum` from
those constants (EIRP, PSD) and by `lora::timeOnAirMs` (airtime); they are a
config guard, **not** a legal determination.

| Parameter | Configured value |
|---|---|
| Centre frequency | 919.900 MHz (fixed channel) |
| Bandwidth | **500 kHz** |
| Spreading factor | SF7 |
| Coding rate | 4/5 |
| TX power (conducted) | 20 dBm (100 mW) |
| Antenna gain / cable loss | 2.0 dBi / 0.5 dB *(placeholders)* |
| **EIRP** | **21.5 dBm (141 mW)** |
| **PSD** (EIRP × 3 kHz / occupied BW) | **0.847 mW/3 kHz** |
| Occupied band (centre ± BW/2) | 919.650 – 920.150 MHz |
| Time-on-air, 14 B command | **11.584 ms** |
| Time-on-air, 22 B reply | **14.144 ms** |
| Beacon duty at 1 Hz | **1.158 %** |

### ACMA LIPD 915–928 MHz comparison

The link uses LoRa (spread-spectrum), which falls under the **digital-modulation
transmitter** rows of the Australian LIPD class licence:

| Limit (digital modulation) | Budget | Configured | Margin |
|---|---|---|---|
| EIRP | ≤ 1 W (30 dBm) | 21.5 dBm (141 mW) | ~8.5 dB under |
| PSD | ≤ 25 mW / 3 kHz | 0.847 mW/3 kHz | ~29× under |
| Occupied bandwidth | inside 915–928 MHz | 919.65–920.15 MHz | > 0.6 MHz each edge |

For reference, the licence's other rows are **frequency hopping** (≤ 1 W EIRP with
≥ 20 hop frequencies — not used here, this is a fixed channel) and the catch-all
**3 mW EIRP**; the digital-modulation rows above are the applicable ones and give
far more headroom.

**Duty-cycle note (open):** the 915–928 digital-modulation rows impose EIRP and
PSD limits but **no mandatory duty-cycle limit**, so `kLoraDutyCyclePercent = 1` is
a self-imposed courtesy figure. The 1 Hz SYNC beacon alone is **1.158 %**
(one 11.584 ms packet per second), which **exceeds that self-imposed 1 %** — raise
the cap or slow the beacon if a hard duty budget is ever imposed. (At the former
BW125 default the beacon was 4.63 %.)

**Why 500 kHz:** a wider bandwidth spreads the same power over more spectrum
(lower PSD) and cuts time-on-air ~4× versus 125 kHz (lower duty, lower collision
risk on a one-master/many-node link). The trade-off is ~6 dB less link budget
(shorter range / less margin), to be re-evaluated on the bench. Occupied bandwidth
≈ the configured bandwidth and must be kept inside the band edges at the chosen
centre.

---

## 8. Sync beacon timing & latency (Rule 6)

* The master stamps `epoch` with its **current UTC as late as the app layer can** —
  immediately before the send (`MasterController::broadcast`/`serviceBeacon`,
  `master_app.cpp`). It is still one app-layer call ahead of the bytes actually
  leaving the antenna, by approximately the radio's TX setup plus the packet
  **time-on-air**.
* On receive, the node subtracts a **fixed latency** equal to the packet airtime
  so the beacon marks the correct instant:
  `kBeaconRadioLatencyS = kLoraAirtimeS` (`config.h:137`), i.e. the Semtech
  time-on-air for the 14-byte SYNC at the configured SF/BW/CR. At the 500 kHz
  default that is **11.584 ms** (was 46.336 ms at BW125). Because the constant is
  *defined as* the computed airtime, it tracks any bandwidth change automatically;
  `test_beacon_latency_equals_airtime` asserts the two stay equal.
* **UNVERIFIED on hardware:** this models airtime only. The radio's fixed TX/RX
  processing delay (PA ramp, FIFO, interrupt latency) is **not** included and must
  be measured on the bench and folded into the constant before flight.

---

## 9. Roll-call

* After a PING the master listens for `kReplyWindowMs`. Each node answers in a slot
  derived from its index in `config::kExpectedNodeIds`
  (`replySlotOffsetMs = index × kReplySlotMs`, 100 ms), so up to
  `kExpectedNodeCount` (12) replies never collide. At 500 kHz one 22-byte reply is
  ~14.1 ms, comfortably inside a 100 ms slot.
* **A node answers only with a recognised roster id (silent until provisioned —
  owner decision 2026-12-12).** The reply decision is `rollCallReplyPlan(id, &slot)`
  (`core/radio_link.cpp`): it answers only when the node's SD calibration `node_id`
  is one of the 12 roster entries, and derives the slot from that index. A node with
  **no** `node_id`, or an id **not** in the roster (e.g. a bench id, or a `SLING-*`
  CSV row id — which is a channel label, not a roll-call id), stays **silent** — it
  must never reply under another node's identity (which would be a false "present")
  or in a slot it does not own (a collision). Receive is never gated, so a silent
  node still receives arm/trigger/sync and logs; the master simply lists it as not
  answering, the honest signal to fix its `CALIB.TXT`. Host-tested by
  `test_radio_safety` (`test_rollcall_silent_without_node_id`,
  `test_rollcall_silent_for_unrostered_id`,
  `test_rollcall_replies_in_assigned_slot_for_rostered_id`).
* The master records **per expected node** whether it was heard (`MasterLink::Slot.seen`).
  The console `nodes` command prints each expected id as `HEARD` or `-----`, so the
  operator sees exactly **which nodes have not answered**
  (`MasterController::printNodes`, `master_app.cpp:295`).
* `allExpectedSeen()` is true **only** when every expected node has answered. Arming
  is **refused on a partial roll-call** (the refusal names the shortfall, e.g.
  `3/5 nodes`); it proceeds only with a logged `arm override <reason>`. The console
  never reports armed on a partial answer
  (`test_rollcall_lists_missing_nodes_and_blocks_all_armed`,
  `test_rollcall_all_appear_and_silent_node_blocks_arm`,
  `test_silent_node_blocks_arm_override_logs`).
