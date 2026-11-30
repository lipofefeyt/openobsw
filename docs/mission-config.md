# openobsw — Mission Configuration

openobsw is a mission-agnostic library. Several parameters are spacecraft-
or mission-specific and must be defined by the integrating project before
flight use. This document lists all such parameters, their roles, and the
values used in the openobsw test harness and host simulation.

---

## Mission-specific parameters

### Spacecraft ID (SCID)

| Property | Value |
|---|---|
| Field width | 10 bits |
| Range | 0x000 – 0x3FF |
| Scope | TC Transfer Frame header (CCSDS 232.0-B) and TM Transfer Frame header (CCSDS 132.0-B) |
| Assigned by | Mission authority (e.g. CCSDS registry or mission operations team) |

The SCID identifies the spacecraft uniquely on the link. It must be
consistent across all uplink and downlink processing:
- The TC frame decoder validates incoming frames against the expected SCID.
- The TM frame builder embeds the SCID in every outgoing frame.

There is one SCID per physical spacecraft. It does not change during the
mission lifetime.

**openobsw test/sim value:** `0x001` (placeholder — not a registered SCID)

---

### Virtual Channel ID (VCID)

| Property | Value |
|---|---|
| Field width | 6 bits (TC), 3 bits (TM) |
| Range | 0x00 – 0x3F (TC) / 0x0 – 0x7 (TM) |
| Scope | TC and TM Transfer Frame headers |

Virtual channels multiplex different traffic streams over a single physical
link. Common assignments:

| VCID | Typical use |
|---|---|
| 0 | Nominal TC / TM |
| 1 | Real-time housekeeping |
| 2 | Stored data downlink |
| 7 | Idle frames |

Mission VCIDs must be agreed with the ground segment.

**openobsw test/sim value:** `0x00`

---

### TM Frame Data Field Length

| Property | Value |
|---|---|
| Type | `uint16_t` in `obsw_tm_frame_config_t` |
| Typical range | 64 – 1105 bytes |
| Constraints | Fixed per virtual channel; agreed with ground segment |

Defines the fixed size of the TM frame data zone. Shorter than the maximum
frame reduces downlink efficiency; longer increases latency between packet
boundaries. Set once per mission and virtual channel.

**openobsw test/sim value:** `64` (placeholder)

---

### TC Frame Maximum Length

| Property | Value |
|---|---|
| Macro | `OBSW_TC_FRAME_MAX_LEN` in `tc_frame.h` |
| Default | `1024` bytes (CCSDS maximum) |

Can be reduced for memory-constrained targets. Override at compile time:

```cmake
target_compile_definitions(obsw PRIVATE OBSW_TC_FRAME_MAX_LEN=256)
```

---

### TM Store Sizing

| Parameter | Macro | Default |
|---|---|---|
| Number of slots | `OBSW_TM_STORE_SLOTS` | {{ OBSW_TM_STORE_SLOTS }} |
| Max packet size | `OBSW_TM_MAX_PACKET_LEN` | {{ OBSW_TM_MAX_PACKET_LEN }} bytes |

`OBSW_TM_STORE_SLOTS` must be a power of two. Size according to the worst-
case TM burst between frame builder calls. Override at compile time:

```cmake
target_compile_definitions(obsw PRIVATE
    OBSW_TM_STORE_SLOTS=64
    OBSW_TM_MAX_PACKET_LEN=512
)
```

---

### Application Process IDs (APIDs)

| Property | Value |
|---|---|
| Field width | 11 bits |
| Range | 0x000 – 0x7FE (0x7FF reserved for idle packets) |
| Assigned by | Mission authority |

APIDs identify the application process that originates or consumes a space
packet. In the TC dispatcher routing table, each handler is registered
against a specific APID (or `0xFFFF` as a wildcard).

APID allocation should be documented in the mission's Packet Utilisation
Standard (PUS) implementation document.

**openobsw test/sim APIDs:**

| APID | Use | Source |
|---|---|---|
| `0x010` | TC destination: every reference TC is sent to it | `apid` of each TC in `srdb/data/telecommands.yaml` (`SRDB_TC_<NAME>_APID`) |
| `0x103` | TM source: every TM packet the OBC sends | `apid_default` in `srdb/data/spacecraft.yaml` (`SRDB_APID_DEFAULT`) |
| `0xFFFF` | Route wildcard: matches any APID | `obsw_tc_route_t` |

Every reference build routes TCs with the wildcard, so a TC is accepted on
any APID today; `0x010` is the address the SRDB, the XTCE export and the
ground tools use.

---

### S6 Memory Map

| Property | Value |
|---|---|
| Type | `obsw_s6_region_t[]` in `obsw_s6_ctx_t` |
| Default | none: a context without regions rejects every S6 TC |

TC(6,2) load, TC(6,5) check and TC(6,9) dump carry 32-bit ground
addresses. Each region maps a ground range `[start, start + size)` to a
local pointer with READ and/or WRITE access. A request is served only if
its whole range lies inside one region granting the needed access;
otherwise it is rejected with TM(1,2) code `0x0006` before memory is
touched. Grant WRITE only on memory that is safe to patch from ground.

**openobsw reference maps:**

| Build | Ground address | Size | Access | Backing |
|---|---|---|---|---|
| Host sim | `0x00000000` | 4 KB | READ, WRITE | patch RAM (matches opensvf `ObcEquipment`) |
| STM32H7 FreeRTOS | `0x00000000` | 4 KB | READ, WRITE | patch RAM |
| STM32H7 FreeRTOS | `0x08000000` | 128 KB | READ | internal flash (image CRC check) |

S6 is not on the SAFE/STANDBY TC whitelist, so memory TCs need NOMINAL.

---

### SAFE/STANDBY TC Whitelist

| Property | Value |
|---|---|
| Source | `safe_allowed: true` in `srdb/data/telecommands.yaml` |
| Generated | `SRDB_SAFE_TC_WHITELIST`, `SRDB_SAFE_TC_COUNT` |
| Rejection | TM(1,2) code `0x0007` |

Every target installs the FSM gate on its dispatcher, so the whitelist is
enforced identically on the host sim, STM32H7, ZynqMP and MSP430. Keep it
to the TCs needed to diagnose the spacecraft and leave SAFE.

**openobsw default:** TC(17,1) ping, TC(8,1) mode functions, TC(9,128)
set OBT, TC(20,3) parameter get.

---

## Integrating openobsw into a mission

1. Define all mission parameters above for your spacecraft.
2. Set SCID and VCID in your `obsw_tm_frame_config_t` instance.
3. Allocate APIDs and populate your `obsw_tc_route_t` routing table.
4. Override compile-time sizing macros in your `CMakeLists.txt` if needed.
   Define the S6 memory map (regions and access) for your memory layout.
5. Implement `obsw_io_ops_t` for your target platform (UART, SpaceWire, etc).
6. Update this document with your mission's actual values before flight.

---

## Summary table

| Parameter | openobsw default | Mission value |
|---|---|---|
| SCID | `0x001` | _to be defined_ |
| VCID (TC) | `0x00` | _to be defined_ |
| VCID (TM) | `0x00` | _to be defined_ |
| TM frame data field length | `64` bytes | _to be defined_ |
| TC frame max length | `1024` bytes | _to be defined_ |
| TM store slots | `32` | _to be defined_ |
| TM max packet length | `1024` bytes | _to be defined_ |
| TC APID (nominal) | `0x010` | _to be defined_ |
| TM source APID | `0x103` | _to be defined_ |
| S6 memory map | sim: 4 KB patch RAM at `0x0` | _to be defined_ |
| SAFE TC whitelist | (17,1) (8,1) (9,128) (20,3) | _to be defined_ |