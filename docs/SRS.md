# openobsw Software Requirements Specification

> **Ref:** OBSW-SRS-001  **Issue:** 1.0  **Baseline:** v{{ obsw.version }}
> **Author:** lipofefeyt

---

## 1. Scope

This document specifies the software requirements for the openobsw core
library and its reference builds (host sim, STM32H7 FreeRTOS, STM32H7
superloop, ZynqMP, MSP430). It is the baseline that tests trace to.

Requirements are derived from public standards only: CCSDS 132.0-B, 133.0-B
and 232.0-B, ECSS-E-ST-70-41C (PUS-C), and ECSS-E-ST-40C for structure.
Mission-specific values (SCID, APIDs, memory map, whitelist) are listed in
[mission-config.md](mission-config.md) and are outside this baseline.

## 2. Conventions

Each requirement is written as:

```
**OBSW-SRS-NNN** `[AREA]` `STATUS` `METHOD`
The software shall ...
```

IDs are grouped in blocks of ten or twenty per area so that new requirements
can sit next to related ones. IDs are never reused.

### Areas

| Tag | Area | Block |
|---|---|---|
| [GEN] | Design constraints | 001–019 |
| [TCF] | TC transfer frame | 020–029 |
| [SPP] | Space packet | 030–039 |
| [TMF] | TM transfer frame | 040–049 |
| [TMS] | TM store | 050–059 |
| [DSP] | TC dispatcher and acceptance | 060–079 |
| [S1] | TC verification | 080–089 |
| [S3] | Housekeeping | 090–109 |
| [S5] | Event reporting | 110–119 |
| [S6] | Memory management | 120–139 |
| [S8] | Function management | 140–149 |
| [S9] | Time management | 150–159 |
| [S17] | Test | 160–169 |
| [S20] | Parameter management | 170–179 |
| [MOD] | Mode management and FDIR | 180–199 |
| [AOC] | Attitude and orbit control | 200–219 |
| [SDB] | Spacecraft Resource Database | 220–239 |
| [SIM] | Host simulation interface | 240–259 |
| [QA] | Product assurance | 260–279 |
| [S11] | Time-based scheduling | 280–289 |
| [S12] | On-board monitoring | 290–299 |
| [S19] | Event-action | 300–309 |
| [UI] | Status display | 310–319 |

### Status

| Status | Meaning |
|---|---|
| DRAFT | Under discussion, not yet baselined |
| BASELINED | Agreed for the current train, not yet implemented |
| IMPLEMENTED | Implemented on `main` and verified by the stated method |
| DEFERRED | Out of scope for the current train, kept for later |
| SUPERSEDED | Replaced by a later requirement |

### Verification methods (ECSS-E-ST-40C)

| Code | Method | Evidence |
|---|---|---|
| T | Test | A test tagged `@verifies` the ID (C: comment above the Unity test; Python: `@pytest.mark.requirement`) |
| A | Analysis | Reasoned argument or measurement recorded with the requirement |
| I | Inspection | Review of code, build or CI configuration (including CI job results), named with the requirement |
| R | Review of design | Design document named with the requirement |

`tools/trace.py` checks that every IMPLEMENTED requirement with method T has
at least one test, that every tag names a known requirement, and writes the
traceability matrix.

---

## 3. Design constraints [GEN]

**OBSW-SRS-001** `[GEN]` `IMPLEMENTED` `T`
The core library shall not call dynamic memory allocation functions (`malloc`, `calloc`, `realloc`, `free`).
*Evidence: `tools/trace.py --lib` symbol check `trace::no_allocator` on the built `libobsw.a`.*

**OBSW-SRS-002** `[GEN]` `IMPLEMENTED` `T`
Core library functions shall take all state through caller-supplied context pointers and shall not keep mutable state at file or global scope.
*Evidence: `tools/trace.py --lib` symbol check `trace::no_writable_globals`: `libobsw.a` defines no data or BSS symbols.*

**OBSW-SRS-003** `[GEN]` `IMPLEMENTED` `I`
The core library shall perform platform I/O only through the `obsw_io_ops_t` read/write interface.
*Evidence: inspection; the core includes no HAL or platform headers.*

**OBSW-SRS-004** `[GEN]` `IMPLEMENTED` `I`
The software shall be written in C11 and build without warnings under `-Wall -Wextra -Wpedantic -Werror` with GCC and Clang.
*Evidence: CI `gcc`/`clang` jobs build with `OBSW_WERROR=ON`.*

**OBSW-SRS-005** `[GEN]` `IMPLEMENTED` `I`
Buffer lengths in the core API shall be `uint16_t` so that the same code builds for 16-bit targets.
*Evidence: MSP430 build; API inspection.*

**OBSW-SRS-006** `[GEN]` `IMPLEMENTED` `I`
The core library shall run without memory errors or undefined behaviour under AddressSanitizer and UndefinedBehaviorSanitizer for the full test suite.
*Evidence: CI `asan` job.*

**OBSW-SRS-007** `[GEN]` `IMPLEMENTED` `A`
On the STM32H7 FreeRTOS build, each task's stack shall hold its worst-case use, including the TM paths it sends, without reaching the end of the stack. *(#170)*
*Evidence: Renode measurement and call-graph analysis in [FreeRTOS architecture, Stack budget](freertos-architecture.md#stack-budget).*

---

## 4. TC transfer frame [TCF]

**OBSW-SRS-020** `[TCF]` `IMPLEMENTED` `T`
The software shall decode the 5-byte TC transfer frame primary header (CCSDS 232.0-B), including the 10-bit spacecraft ID and the frame length.

**OBSW-SRS-021** `[TCF]` `IMPLEMENTED` `T`
The software shall reject a TC transfer frame whose frame error control field does not match the CRC-16/CCITT (polynomial 0x1021, initial value 0xFFFF) computed over the rest of the frame.

**OBSW-SRS-022** `[TCF]` `IMPLEMENTED` `T`
The software shall reject a TC transfer frame that is shorter than its minimum length or whose declared length disagrees with the received length or exceeds the buffer.

**OBSW-SRS-023** `[TCF]` `IMPLEMENTED` `T`
The software shall use a single CRC-16/CCITT implementation for TC frame checking, TM frame FECF generation and S6 memory checks.

---

## 5. Space packet [SPP]

**OBSW-SRS-030** `[SPP]` `IMPLEMENTED` `T`
The software shall encode and decode the 6-byte space packet primary header (CCSDS 133.0-B), including version, type, secondary header flag, 11-bit APID, sequence flags, 14-bit sequence count and data length.

**OBSW-SRS-031** `[SPP]` `IMPLEMENTED` `T`
The software shall reject a space packet whose buffer is shorter than its primary header or than the length the header declares.

---

## 6. TM transfer frame [TMF]

**OBSW-SRS-040** `[TMF]` `IMPLEMENTED` `T`
The software shall build TM transfer frames (CCSDS 132.0-B) with a fixed data field length set by the caller, carrying the spacecraft ID, virtual channel ID and master and virtual channel frame counts.

**OBSW-SRS-041** `[TMF]` `IMPLEMENTED` `T`
The software shall fill any unused part of a TM frame data field with an idle space packet.

**OBSW-SRS-042** `[TMF]` `IMPLEMENTED` `T`
When FECF is enabled, the software shall append a CRC-16/CCITT frame error control field to each TM frame; when disabled, it shall not.

**OBSW-SRS-043** `[TMF]` `IMPLEMENTED` `T`
The TM frame builder shall reject null arguments and output buffers too small for the configured frame.

---

## 7. TM store [TMS]

**OBSW-SRS-050** `[TMS]` `IMPLEMENTED` `T`
The software shall buffer outgoing TM packets in a fixed-capacity FIFO, statically sized by `OBSW_TM_STORE_SLOTS` and `OBSW_TM_MAX_PACKET_LEN`.

**OBSW-SRS-051** `[TMS]` `IMPLEMENTED` `T`
The TM store shall reject a packet larger than `OBSW_TM_MAX_PACKET_LEN`, and shall reject a new packet when full without overwriting stored packets.

**OBSW-SRS-052** `[TMS]` `IMPLEMENTED` `T`
The TM store shall run each enqueue and dequeue between a lock and an unlock call supplied with `obsw_tm_store_set_lock`, on every return path, and shall run without a lock when none is supplied. The STM32H7 FreeRTOS build supplies `taskENTER_CRITICAL`/`taskEXIT_CRITICAL`, since its PUS, FDIR and Mode Manager tasks share one store. *(#150)*

**OBSW-SRS-053** `[TMS]` `IMPLEMENTED` `T`
The TM store shall assign the CCSDS packet sequence count of every packet with a full primary header, under its lock, in the order packets are enqueued, starting at 0 after initialisation and wrapping modulo 2^14, keeping the packet's sequence flags. A packet rejected because the store is full shall still take a count. TM from all services and tasks that share a store therefore never repeats a count. *(#151)*

**OBSW-SRS-054** `[TMS]` `IMPLEMENTED` `T`
The TM store shall accept a packet given as two pieces, header and data, and copy both straight into its slot, with the same size limit and sequence count as a single-piece packet. `obsw_pus_tm_build()` shall use it, so building a TM packet needs no packet-sized buffer on the caller's stack. *(#170)*

---

## 8. TC dispatcher and acceptance [DSP]

**OBSW-SRS-060** `[DSP]` `IMPLEMENTED` `T`
The software shall route each parsed TC to the first entry of a static routing table matching its APID (or a wildcard APID), service type and subtype.

**OBSW-SRS-061** `[DSP]` `IMPLEMENTED` `T`
The software shall reject a TC that matches no route, without calling any handler, and report it with TM(1,2): code `0x0002` when no route exists for the service, `0x0003` when the service is routed but the subtype is not.

**OBSW-SRS-062** `[DSP]` `IMPLEMENTED` `T`
The software shall support an acceptance gate that is consulted before routing; a TC refused by the gate shall not reach its handler and shall be reported with TM(1,2).

**OBSW-SRS-063** `[DSP]` `IMPLEMENTED` `T`
Every reference build with a mode machine shall install the mode gate (OBSW-SRS-182) on its dispatcher.
*Evidence: `test_tc_pipeline`; `test/system` for the host sim.*

**OBSW-SRS-064** `[DSP]` `IMPLEMENTED` `T`
The software shall drop, without a response, a TC packet that cannot be parsed or lacks a PUS secondary header.

**OBSW-SRS-065** `[DSP]` `IMPLEMENTED` `I`
On the STM32H7 FreeRTOS build, a well-formed TC that arrives when the TC queue to the PUS task is full shall be rejected with TM(1,2) code `0x0008`, sent before that frame's `0xFF`, instead of being dropped without a report. *(#152)*
*Evidence: inspection of `src/task/tmtc.c`; Renode `renode/test_framing.py --target stm32h7-freertos` (a burst of 12 pings: each gets TM(1,1) and TM(1,7), or TM(1,2) `0x0008`; local, not in CI).*

**OBSW-SRS-066** `[DSP]` `IMPLEMENTED` `T`
The software shall reject a TC packet whose last two bytes do not match the CRC-16/CCITT (polynomial 0x1021, initial value 0xFFFF, big-endian) computed over the rest of the packet, before the acceptance gate and routing, without calling any handler, and report it with TM(1,2) code `0x0009`. The packet error control field shall not be part of the user data passed to the handler. TCs stored by S11 and S19 shall be checked the same way when stored and again when released. *(#173)*

---

## 9. TC verification [S1]

**OBSW-SRS-080** `[S1]` `IMPLEMENTED` `T`
The software shall report TC acceptance success as TM(1,1), acceptance failure as TM(1,2), completion success as TM(1,7) and completion failure as TM(1,8), each carrying the TC packet ID and sequence control.

**OBSW-SRS-081** `[S1]` `IMPLEMENTED` `T`
TM(1,2) and TM(1,8) shall carry a 16-bit failure code: `0x0002` unknown service, `0x0003` unknown subtype, `0x0004` execution error, `0x0005` malformed or invalid application data, `0x0006` memory address not accessible, `0x0007` TC not allowed in the current mode, `0x0008` TC not taken because the target's TC queue is full, `0x0009` TC packet error control (CRC) mismatch.

**OBSW-SRS-082** `[S1]` `IMPLEMENTED` `T`
Every TC handler shall issue an acceptance report (TM(1,1) or TM(1,2)) before executing, and a completion report (TM(1,7) or TM(1,8)) after a successful acceptance.

**OBSW-SRS-083** `[S1]` `IMPLEMENTED` `T`
Every TC handler shall reject truncated or inconsistent user data with TM(1,2) code `0x0005` before reading beyond the TC's user data field.

---

## 10. Housekeeping [S3]

**OBSW-SRS-090** `[S3]` `IMPLEMENTED` `T`
The software shall emit TM(3,25) for each enabled housekeeping set when its collection interval, counted in control ticks, elapses, and reload the interval.
*Evidence: S3 unit tests; `test/system` on the host sim; Renode STM32H7 FreeRTOS `renode/test_hk_interval_stm32h7.py` (FDIR full tick, spacing from packet OBT; #51).*

**OBSW-SRS-091** `[S3]` `IMPLEMENTED` `T`
The software shall enable a set and set its interval on TC(3,5), and disable it on TC(3,6); an unknown set ID shall be rejected with TM(1,2).
*Evidence: S3 unit tests; `test/system` on the host sim; Renode STM32H7 FreeRTOS `renode/test_hk_interval_stm32h7.py` (re-time while enabled, disable, unknown SID).*

**OBSW-SRS-092** `[S3]` `IMPLEMENTED` `T`
TM(3,25) shall carry the set ID followed by each parameter in definition order, big-endian, at its declared size (1, 2 or 4 bytes; 4-byte floats as IEEE 754).

**OBSW-SRS-093** `[S3]` `IMPLEMENTED` `T`
The software shall create a housekeeping set on TC(3,1) from a set ID, interval and list of S20 parameter IDs; the set shall start disabled and report the parameters' live values.

**OBSW-SRS-094** `[S3]` `IMPLEMENTED` `T`
The software shall reject TC(3,1) without changing state when the set ID exists, a parameter ID is unknown, the parameter count is zero or disagrees with the length, or the report would not fit one TM packet (code `0x0005`), and when no set slot or parameter storage is left (code `0x0004`).

**OBSW-SRS-095** `[S3]` `IMPLEMENTED` `T`
The software shall emit TM(3,25) for a set on demand, independent of its schedule.

**OBSW-SRS-097** `[S3]` `IMPLEMENTED` `T`
Every boot-time housekeeping set a build reports shall have the parameter count, order and widths of its SRDB definition, so the generated XTCE decodes it. Widths shall come from the generated `SRDB_HK_<SET>_SIZES`, and a build shall not report a set whose parameters it cannot measure.
*Evidence: `test/system` decodes every sim set against the SRDB; `_Static_assert` on parameter counts in every target.*

**OBSW-SRS-096** `[S3]` `IMPLEMENTED` `T`
The software shall delete housekeeping sets created by TC(3,1) on TC(3,3) (`N | set_id × N`), all or nothing: TM(1,2) code `0x0005` with no set deleted if the data is malformed or any set is unknown, repeated, a boot-time set or enabled. Freed set slots and parameter storage shall be reusable by later TC(3,1). *(#91)*

---

## 11. Event reporting [S5]

**OBSW-SRS-110** `[S5]` `IMPLEMENTED` `T`
The software shall report events as TM(5,1) to TM(5,4) for informational, low, medium and high severity, carrying the event ID and any auxiliary data.

**OBSW-SRS-111** `[S5]` `IMPLEMENTED` `T`
A high-severity event whose ID is in the configured safe-trigger list shall command the mode machine to SAFE; other events shall not change the mode. On every target the configured list shall be the one generated from the SRDB (`safe_trigger: true` events).

---

## 12. Memory management [S6]

**OBSW-SRS-120** `[S6]` `IMPLEMENTED` `T`
The software shall write the data of TC(6,2) to memory at the given ground address.

**OBSW-SRS-121** `[S6]` `IMPLEMENTED` `T`
The software shall compute a CRC-16/CCITT over a memory range on TC(6,5), and report TM(6,10) if it matches the expected value or TM(6,11) with the computed value if not.

**OBSW-SRS-122** `[S6]` `IMPLEMENTED` `T`
The software shall report the contents of a memory range as TM(6,6) on TC(6,9), and reject a dump larger than one TM packet.

**OBSW-SRS-123** `[S6]` `IMPLEMENTED` `T`
The software shall serve an S6 request only if its whole address range lies inside one configured region granting the needed access (write for load, read for check and dump), and otherwise reject it with TM(1,2) code `0x0006` before touching memory. With no regions configured, every S6 request shall be rejected.

**OBSW-SRS-124** `[S6]` `IMPLEMENTED` `T`
Address range checks shall be free of integer overflow, including ranges near the top of the 32-bit address space.

---

## 13. Function management [S8]

**OBSW-SRS-140** `[S8]` `IMPLEMENTED` `T`
The software shall execute the function registered under the function ID of TC(8,1), passing it the TC's argument bytes, and report TM(1,8) if the function fails.

**OBSW-SRS-141** `[S8]` `IMPLEMENTED` `T`
The software shall reject TC(8,1) for an unknown function ID (code `0x0004`) or an argument length larger than the TC carries (code `0x0005`), without calling any function.

**OBSW-SRS-142** `[S8]` `IMPLEMENTED` `T`
The reference builds shall register function 1 to command NOMINAL, function 2 to command SAFE and function 3 to command STANDBY. The host sim and the ZynqMP build shall also register function 4 to set the pointing target (OBSW-SRS-206), and the host sim functions 5 and 6 to start and stop a thruster burn (OBSW-SRS-209).
*Evidence: `test/system` on the host sim; Renode ZynqMP NOMINAL test; inspection of `src/platform/zynqmp/main.c` for function 4.*

**OBSW-SRS-143** `[S8]` `IMPLEMENTED` `T`
A function table entry may carry a check. When the check refuses the TC, the software shall reject it before acceptance with TM(1,2) carrying the code the check returns (`0x0005` for bad arguments, `0x0007` when not allowed in the current mode), without calling the function. *(#175, #180)*

---

## 14. Time management [S9]

**OBSW-SRS-150** `[S9]` `IMPLEMENTED` `T`
The software shall keep on-board time as CUC-4,2: 32-bit seconds and a 16-bit fraction of 1/65536 s.

**OBSW-SRS-151** `[S9]` `IMPLEMENTED` `T`
On-board time shall advance by the elapsed time of each control tick with no accumulated rounding error over repeated ticks.

**OBSW-SRS-152** `[S9]` `IMPLEMENTED` `T`
The software shall set on-board time to the value carried by TC(9,128) and reject a TC with fewer than 6 bytes of user data.

**OBSW-SRS-153** `[S9]` `IMPLEMENTED` `T`
Every TM packet of the host sim and the STM32H7 FreeRTOS build shall carry the whole seconds of on-board time in the 4-byte time field of its secondary header: in the host sim the time of the last control tick or TC(9,128), in the FreeRTOS build the time read by the reporting task before it reports. The verification reports of the TC(9,128) that sets the time carry the time before the change. Targets without on-board time (MSP430, STM32H7 and ZynqMP bare-metal loops) leave the field at zero.
*Evidence: `test/system` for the host sim; inspection of `src/task/pus.c`, `src/task/fdir.c` and `src/task/mode.c` for FreeRTOS.*

---

## 15. Test [S17]

**OBSW-SRS-160** `[S17]` `IMPLEMENTED` `T`
The software shall answer TC(17,1) with TM(1,1), TM(17,2) and TM(1,7), in that order.

---

## 16. Parameter management [S20]

**OBSW-SRS-170** `[S20]` `IMPLEMENTED` `T`
The software shall set the 32-bit raw value of a parameter on TC(20,1) and report it as TM(20,2) on TC(20,3).

**OBSW-SRS-171** `[S20]` `IMPLEMENTED` `T`
The software shall reject TC(20,1) and TC(20,3) for an unknown parameter ID (code `0x0004`) or truncated user data (code `0x0005`).

**OBSW-SRS-172** `[S20]` `IMPLEMENTED` `T`
Each S20 parameter shall carry its SRDB type (unsigned, signed or float), taken from the generated SRDB header, and services that use parameter values numerically shall convert them according to that type.

---

## 17. Mode management and FDIR [MOD]

**OBSW-SRS-180** `[MOD]` `IMPLEMENTED` `T`
The software shall provide the modes STANDBY, SAFE and NOMINAL, start in STANDBY, and allow SAFE ↔ NOMINAL and any mode → STANDBY transitions.

**OBSW-SRS-181** `[MOD]` `IMPLEMENTED` `T`
The software shall call the configured entry hook on each transition into SAFE, count SAFE entries, and call the exit hook only when leaving SAFE.

**OBSW-SRS-182** `[MOD]` `IMPLEMENTED` `T`
In SAFE and STANDBY, the software shall accept only the TCs on the configured whitelist and reject all others with TM(1,2) code `0x0007`; in NOMINAL it shall accept all routed TCs.

**OBSW-SRS-183** `[MOD]` `IMPLEMENTED` `T`
The SAFE/STANDBY whitelist shall be generated from the SRDB (`safe_allowed`) and shall be the same on every reference build.
*Evidence: SRDB codegen test; inspection that every build uses `SRDB_SAFE_TC_WHITELIST`.*

**OBSW-SRS-184** `[MOD]` `IMPLEMENTED` `T`
The software shall provide a software watchdog that calls its expiry handler once when not kicked for the configured number of ticks; a kick shall reload the count.

**OBSW-SRS-185** `[MOD]` `IMPLEMENTED` `T`
Watchdog expiry shall raise a high-severity event that commands SAFE.

**OBSW-SRS-186** `[MOD]` `IMPLEMENTED` `T`
Mode values reported in telemetry shall use the SRDB `obc_mode` enumeration (STANDBY=0, SAFE=1, NOMINAL=2), independent of the internal encoding.

**OBSW-SRS-187** `[MOD]` `IMPLEMENTED` `T`
In STANDBY the software shall command SAFE once `standby_safe_timeout` seconds (SRDB `0x0008`, default 300) have elapsed without ground contact; a timeout of 0 shall command SAFE on the first STANDBY tick.

**OBSW-SRS-188** `[MOD]` `IMPLEMENTED` `T`
Receiving a well-formed TC in STANDBY, whether accepted or rejected, shall restart the STANDBY countdown, and leaving STANDBY shall reset it A TC rejected for its CRC (OBSW-SRS-066) is not well-formed.

**OBSW-SRS-189** `[MOD]` `IMPLEMENTED` `I`
The STM32H7 FreeRTOS build shall read the timeout from its S20 table each second, so TC(20,1) changes take effect without a restart, and shall initialise it from the build option `OBSW_STANDBY_SAFE_TIMEOUT_S`.
*Evidence: inspection of `src/task/mode.c`, `src/task/pus.c` and `targets/stm32h7/CMakeLists.txt`.*

**OBSW-SRS-190** `[MOD]` `IMPLEMENTED` `T`
The host sim and the STM32H7 FreeRTOS build shall report every mode transition as an S5 event without auxiliary data: `safe_mode_entry` (`0x0002`, high severity) on entering SAFE, `standby_entry` (`0x0004`, informational) on entering STANDBY and `nominal_entry` (`0x0005`, informational) on entering NOMINAL. The mode at boot shall not be reported, and these reports shall not themselves command a mode change. The host sim shall report the event with the TC or in the control tick that changed the mode; the FreeRTOS build at the next Mode Manager tick (within 1 s).
*Evidence: `test/system` for the host sim; inspection of `src/task/mode.c` for FreeRTOS.*

**OBSW-SRS-191** `[MOD]` `IMPLEMENTED` `T`
The software shall provide a task liveness monitor that, ticked once per cycle with one counter per monitored task, reports the first task whose counter has not changed for that task's own deadline in ticks, and keeps reporting it once reported. *(#174)*

**OBSW-SRS-192** `[MOD]` `IMPLEMENTED` `I`
On the STM32H7 FreeRTOS build, the FDIR task shall kick the hardware watchdog only while the TMTC, PUS and AOCS tasks have each run a loop iteration within the last 1 s and the Mode Manager within the last 3 s, using the monitor of OBSW-SRS-191 with a 200 ms tick. Once a task is late, FDIR shall stop kicking, so the board resets within that deadline plus the 4 s watchdog timeout. *(#174)*
*Evidence: Renode `renode/test_task_watchdog_stm32h7.py` (image built with `OBSW_TASK_HANG_TEST=ON`: hanging each task resets the machine, a healthy image is not reset; local, not in CI); inspection of `src/task/fdir.c` and the four task loops. Not yet tested on the board.*

**OBSW-SRS-193** `[MOD]` `IMPLEMENTED` `T`
Before it stops kicking, the STM32H7 FreeRTOS build shall store the late task in memory that survives the reset, and after a hardware watchdog reset shall report the `watchdog_reset` event (`0x0011`, medium severity) once at boot, after `boot_complete`, with the task as one byte: 1 TMTC, 2 PUS, 3 AOCS, 4 MODE, or 0 when none was stored (FDIR itself stalled, or was starved by a higher-priority task). The stored task shall be read and cleared on every boot, and contents that do not form a valid record shall read as 0. *(#174)*
*Evidence: `test_task_monitor` for the record; Renode `renode/test_task_watchdog_stm32h7.py` reads the record after each reset and finds the hung task; inspection of `src/task/fdir.c` for the event, which the Renode build cannot raise (it does not read the reset cause). Not yet tested on the board.*

---

## 18. Attitude and orbit control [AOC]

**OBSW-SRS-200** `[AOC]` `IMPLEMENTED` `T`
In SAFE, the software shall command magnetorquer dipoles m = −k·dB/dt from consecutive magnetometer samples, outputting zero on the first sample.

**OBSW-SRS-201** `[AOC]` `IMPLEMENTED` `T`
The B-dot controller shall limit each dipole component to the configured maximum.

**OBSW-SRS-202** `[AOC]` `IMPLEMENTED` `T`
The B-dot controller shall high-pass filter dB/dt with a first-order washout of time constant τ (`bdot_hpf_tau`), attenuating slow field drift while passing attitude-rate content; τ = 0 shall disable the filter.

**OBSW-SRS-203** `[AOC]` `IMPLEMENTED` `T`
In NOMINAL, the software shall command reaction-wheel torque τ = −Kp·q_err,vec − Kd·ω from the star-tracker quaternion, the target quaternion and gyro rate, limiting each component to the configured maximum.

**OBSW-SRS-204** `[AOC]` `IMPLEMENTED` `T`
Controller gains (`bdot_gain`, `bdot_hpf_tau`, `adcs_kp`, `adcs_kd`) shall be changeable at run time through S20.

**OBSW-SRS-205** `[AOC]` `IMPLEMENTED` `T`
Quaternion operations shall reject a zero-norm quaternion and null inputs instead of producing undefined values.

**OBSW-SRS-206** `[AOC]` `IMPLEMENTED` `T`
In NOMINAL, the target quaternion shall be the nadir attitude (body −z towards the Earth, +x along-track) by default, or an inertial body-to-ECI quaternion commanded with TC(8,1) function 4. Function 4 shall take one byte, mode 0 (NADIR), or 17 bytes, mode 1 (INERTIAL) followed by the quaternion as four big-endian float32; any other argument, or a quaternion whose norm differs from 1 by more than 1e-3 or is not finite, shall be rejected with TM(1,2) code `0x0005` and leave the target unchanged. *(#175)*

**OBSW-SRS-207** `[AOC]` `IMPLEMENTED` `T`
Entering SAFE shall set the pointing mode back to NADIR, so that a commanded target is never reused after leaving SAFE. *(#175)*

**OBSW-SRS-208** `[AOC]` `IMPLEMENTED` `T`
The host sim shall report HK set 8 (`aocs_pointing_hk`) with the pointing mode, the target quaternion in use and the attitude error from it. *(#175)*

**OBSW-SRS-209** `[AOC]` `IMPLEMENTED` `T`
TC(8,1) function 5 shall start a thruster burn from 16 bytes of arguments: duration [s] and force on the three body axes [N], each a big-endian float32. It shall be rejected with TM(1,2) code `0x0005`, giving no force, if any value is not finite, the duration is not positive, or a force component exceeds ± `thruster_max_force` (S20 `0x3021`). An accepted burn shall output its force for its duration and zero after, scaling its last, partial control step so the impulse equals force × duration; a new burn shall replace one in progress. Function 6, with no arguments, shall end any burn, so the force is zero from the next control step. *(#180)*

**OBSW-SRS-210** `[AOC]` `IMPLEMENTED` `T`
Burns shall run in NOMINAL only: function 5 shall be rejected with TM(1,2) code `0x0007` in any other mode, and leaving NOMINAL shall end a burn in progress. Function 6 shall be accepted in every mode. *(#180)*

---

## 19. Spacecraft Resource Database [SDB]

**OBSW-SRS-220** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall define parameters, telecommands, events and housekeeping sets in YAML and validate IDs, ranges, types and cross-references on load.

**OBSW-SRS-221** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall generate a C header with parameter, event, HK set and telecommand identifiers, each parameter's S20 value type, the safe-trigger event list, the SAFE TC whitelist and parameter enumeration values.

**OBSW-SRS-222** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall generate an XTCE 1.2 mission database whose HK containers match the TM(3,25) layout produced on board.

**OBSW-SRS-223** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall compose a base database with contributions, rejecting ID or name collisions, without modifying the base.

**OBSW-SRS-224** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall export to and import from CSV without loss.

**OBSW-SRS-225** `[SDB]` `IMPLEMENTED` `T`
The SRDB shall describe telecommands whose last argument repeats a number of times given by an earlier unsigned argument (`count_from`), reject any other use of `count_from` on load, and export such arguments to XTCE as an `ArrayArgumentType` sized by that argument. *(#92)*

---

## 20. Host simulation interface [SIM]

**OBSW-SRS-240** `[SIM]` `IMPLEMENTED` `T`
The host sim shall exchange framed messages over stdin/stdout: TC (0x01) and sensor (0x02) in; actuator (0x03), TM (0x04) and end-of-tick (0xFF) out, each with a big-endian 16-bit length.

**OBSW-SRS-241** `[SIM]` `IMPLEMENTED` `T`
The host sim shall answer every TC frame with all TM it produces before the next end-of-tick marker.

**OBSW-SRS-244** `[SIM]` `IMPLEMENTED` `T`
The host sim shall emit all TM produced during a sensor tick, including housekeeping and monitoring events, before that tick's end-of-tick marker.

**OBSW-SRS-245** `[SIM]` `IMPLEMENTED` `T`
The host sim shall implement wire protocol v5, in which the sensor frame (0x02) is the 50-byte `obsw_sensor_frame_t` of `sim/sensor_inject.h` (the 47-byte v3 frame followed by `int16 obc_temperature_raw` and `uint8 thermal_valid`, unchanged from v4), print the protocol version in its start-up banner, and on a sensor frame of any other length report the length on stderr and exit with status 2.

**OBSW-SRS-246** `[SIM]` `IMPLEMENTED` `T`
When a sensor frame has `thermal_valid` set, the host sim shall write `obc_temperature_raw` into `obc_temperature` (S20 0x0001, SRDB raw counts) before that tick's S12 monitoring and housekeeping; when it is clear, `obc_temperature` shall keep its last value, set by an earlier frame or by TC(20,1).

**OBSW-SRS-248** `[SIM]` `IMPLEMENTED` `T`
In wire protocol v5, the actuator frame (0x03) shall be the 41-byte `obsw_actuator_frame_t`: the 29-byte v4 frame followed by the thruster force on the three body axes (float32, little-endian), which the host sim shall set each tick to the force of the burn in progress, zero otherwise. *(#180)*

**OBSW-SRS-247** `[SIM]` `IMPLEMENTED` `I`
On the targets that speak wire protocol v5 over a UART (STM32H7 FreeRTOS, STM32H7 superloop, ZynqMP), the software shall read every frame to the end of its declared length, also a frame too long to keep, whose body it shall drop, and shall answer every frame with one `0xFF`; on STM32H7 FreeRTOS a frame may also end early by timeout (OBSW-SRS-249). ZynqMP shall drain TM packets up to `OBSW_TM_MAX_PACKET_LEN`. *(#152)*
*Evidence: inspection of `src/task/tmtc.c`, `src/platform/stm32h7/main.c` and `src/platform/zynqmp/main.c`; Renode `renode/test_framing.py` on each of the three targets (local, not in CI).*

**OBSW-SRS-249** `[SIM]` `IMPLEMENTED` `I`
On the STM32H7 FreeRTOS build, the TMTC task shall wait for each byte of a frame by blocking, not by busy-waiting, so the lower-priority tasks keep running while a frame arrives. When the next byte of a frame does not arrive within 50 ms, it shall abandon the frame, answer it with one `0xFF`, count it as a framing error in the link statistics, and wait for a new frame. A stalled or very long frame shall therefore not stop the hardware watchdog from being kicked. The superloop and ZynqMP builds, which have no hardware watchdog, still wait without a timeout. *(#183)*
*Evidence: inspection of `src/task/tmtc.c`; Renode `renode/test_framing.py --target stm32h7-freertos`, checks 5 and 6 (local, not in CI).*

**OBSW-SRS-242** `[SIM]` `IMPLEMENTED` `T`
The host sim shall boot in SAFE.

**OBSW-SRS-243** `[SIM]` `IMPLEMENTED` `T`
The host sim shall route S3, S6, S8, S9, S11, S12, S17, S19 and S20 and expose 4 KB of readable and writable S6 memory at ground address 0.

---

## 21. Time-based scheduling [S11]

Scope (#79): S11, S12 and S19 are in scope for v0.18; S15 is deferred and S23 out of scope. For all three, subtype numbers and data layouts follow opensvf's `PusService11`, `PusService12` and `PusService19` codecs so the same campaigns run against both; alignment with the ECSS-E-ST-70-41C subtype numbering is to be reviewed.

**OBSW-SRS-280** `[S11]` `IMPLEMENTED` `T`
The software shall insert a time-tagged activity on TC(11,4), holding a CUC-4,2 release time and a complete TC space packet, and give it the next request ID in insertion order since boot (starting at 1, never 0, never one in use).

**OBSW-SRS-281** `[S11]` `IMPLEMENTED` `T`
The software shall reject TC(11,4) without changing state when the embedded TC is not a PUS TC space packet, is longer than `OBSW_S11_TC_MAX_LEN` (64 bytes) or is itself an S11 TC (code `0x0005`), and when the schedule is full (code `0x0004`).

**OBSW-SRS-282** `[S11]` `IMPLEMENTED` `T`
Each control tick, while the schedule is enabled, the software shall release every activity whose time tag is at or before OBT, earliest first and in insertion order for equal tags, removing it from the schedule and dispatching it through the TC dispatcher, so it gets the acceptance checks, SAFE/STANDBY gate and S1 reports of an uplinked TC at release time. A tag already in the past shall be released on the next tick.

**OBSW-SRS-283** `[S11]` `IMPLEMENTED` `T`
The software shall delete the activity with a given request ID on TC(11,5), rejecting an unknown ID with code `0x0005`, and delete all activities on TC(11,6).

**OBSW-SRS-284** `[S11]` `IMPLEMENTED` `T`
The software shall disable the schedule on TC(11,18), holding activities without releasing or dropping them, and enable it on TC(11,17), after which overdue activities are released.

**OBSW-SRS-285** `[S11]` `IMPLEMENTED` `T`
The host sim and STM32H7 FreeRTOS builds shall route TC(11,4), (11,5), (11,6), (11,17) and (11,18) and run the schedule against OBT every control tick (FreeRTOS: the PUS task, at least every 100 ms).
*Evidence: `test/system` for the host sim; inspection of `src/task/pus.c` for FreeRTOS.*

---

## 22. On-board monitoring [S12]

**OBSW-SRS-290** `[S12]` `IMPLEMENTED` `T`
The software shall add, or replace for the same parameter, a monitoring definition on TC(12,3): S20 parameter ID, low and high limits (IEEE 754 float, NaN disabling that check), low and high event IDs and severity.

**OBSW-SRS-291** `[S12]` `IMPLEMENTED` `T`
The software shall reject TC(12,3) without changing state when the data is truncated, the parameter is unknown, the severity is outside 1..4 or the low limit exceeds the high limit (code `0x0005`), and when the definition table is full (code `0x0004`).

**OBSW-SRS-292** `[S12]` `IMPLEMENTED` `T`
Each control tick, while monitoring is enabled, the software shall compare every monitored parameter's current value with its limits and raise the definition's S5 event, with the value as auxiliary data (one big-endian IEEE 754 float32, whatever the parameter's type), once on entry into a low or high out-of-limit state; the event shall not repeat until the value returns inside that limit. The SRDB shall declare that auxiliary layout for the limit events it defines, and the build shall fail if a declared length differs.

**OBSW-SRS-293** `[S12]` `IMPLEMENTED` `T`
The software shall disable monitoring on TC(12,2), keeping the definitions, and enable it on TC(12,1), clearing every latched out-of-limit state.

**OBSW-SRS-294** `[S12]` `IMPLEMENTED` `T`
The software shall delete the definition for a parameter on TC(12,4), rejecting an unknown parameter with code `0x0005`, and delete all definitions on TC(12,5).

**OBSW-SRS-295** `[S12]` `IMPLEMENTED` `T`
Monitoring events shall be reported through S5, so that a high-severity event on the safe-trigger list commands SAFE on the host sim and on the STM32H7 FreeRTOS build. On the FreeRTOS build the transition shall be atomic with respect to the Mode Manager's own transitions, and a recover-to-NOMINAL request still pending from before that transition shall be discarded.

**OBSW-SRS-296** `[S12]` `IMPLEMENTED` `T`
The host sim and STM32H7 FreeRTOS builds shall route TC(12,1) to TC(12,5) and run the monitoring check every control tick (FreeRTOS: the FDIR full tick).
*Evidence: `test/system` for the host sim; inspection of `src/task/pus.c` and `src/task/fdir.c` for FreeRTOS.*

---

## 23. Event-action [S19]

**OBSW-SRS-300** `[S19]` `IMPLEMENTED` `T`
The software shall add, or replace for the same event, an event-action definition on TC(19,1): an S5 event ID and the action TC as a complete space packet.

**OBSW-SRS-301** `[S19]` `IMPLEMENTED` `T`
The software shall reject TC(19,1) without changing state when the action is not a TC space packet with a PUS secondary header, is longer than `OBSW_S19_ACTION_MAX_LEN` (64 bytes), or is itself an S19 TC (code `0x0005`), and when the definition table is full (code `0x0004`).

**OBSW-SRS-302** `[S19]` `IMPLEMENTED` `T`
When an event with a definition is raised, the software shall queue its action and dispatch it on the next control tick through the TC dispatcher, so the action gets the same acceptance checks, SAFE/STANDBY gate and S1 reports as an uplinked TC; an action whose definition was deleted before dispatch shall be skipped. Events trigger reactions even when their TM(5,x) does not fit the TM store.

**OBSW-SRS-303** `[S19]` `IMPLEMENTED` `T`
The software shall delete the definition for an event on TC(19,2), rejecting an unknown event with code `0x0005`, and delete all definitions on TC(19,3).

**OBSW-SRS-304** `[S19]` `IMPLEMENTED` `T`
The software shall enable event-action on TC(19,4) and disable it on TC(19,5), keeping the definitions and dropping queued actions.

**OBSW-SRS-305** `[S19]` `IMPLEMENTED` `T`
The action queue shall hold `OBSW_S19_QUEUE_LEN` actions per tick; further actions shall be dropped and counted.

**OBSW-SRS-306** `[S19]` `IMPLEMENTED` `T`
The host sim shall route TC(19,1) to TC(19,5) and react to every S5 event it raises. The STM32H7 FreeRTOS build shall route them and react to S12 monitoring events.
*Evidence: `test/system` for the host sim; inspection of `src/task/pus.c` for FreeRTOS.*

---

## 24. Status display [UI]

**OBSW-SRS-310** `[UI]` `IMPLEMENTED` `T`
The software shall lay out a status snapshot (mode, OBT, reset cause, TC/TM link counters, last TM, last event, AOCS control law, magnetic field, commanded dipole, uptime, watchdog count) as a fixed grid of 26 x 10 characters with every field at a fixed column, space-padded, with one semantic style per row, without dynamic allocation or formatted-output library calls.

**OBSW-SRS-311** `[UI]` `IMPLEMENTED` `T`
Displayed numbers shall saturate at the largest value their field can show instead of wrapping or overflowing it; NaN shall show as `nan`, and invalid sensor or actuator data shall show as absent.

**OBSW-SRS-312** `[UI]` `IMPLEMENTED` `T`
The software shall count TC frames received, TM packets sent, TM(1,2)/TM(1,8) failure reports sent and frames abandoned mid-frame (#183) with counters that saturate at 999999, and record the service and subservice of the last TM and the event ID and severity of the last TM(5,1..4). A packet too short for the PUS-C TM secondary header shall be counted but not classified.

**OBSW-SRS-313** `[UI]` `IMPLEMENTED` `I`
The STM32H7 FreeRTOS build shall show the dashboard on the ST7735R LCD once per second from the FDIR task only, redrawing only the character cells that changed since the previous frame.
*Evidence: inspection of `src/task/fdir.c` and `src/hal/stm32h7/lcd_dash.c`.*

---

## 25. Product assurance [QA]

**OBSW-SRS-260** `[QA]` `IMPLEMENTED` `I`
Each release shall be tagged and described in `CHANGELOG.md`.

**OBSW-SRS-261** `[QA]` `IMPLEMENTED` `I`
CI shall fail when an IMPLEMENTED requirement with method T has no tagged test, or a test names an unknown requirement.
*Evidence: `tools/trace.py` CI step.*

**OBSW-SRS-262** `[QA]` `IMPLEMENTED` `I`
CI shall measure line coverage of the core library and fail below 90%.
*Evidence: CI `coverage` job (`gcovr --fail-under-line 90` over `src/{ccsds,tc,tm,pus,fdir,aocs,time,ui}`, after unit, integration and system tests).*

**OBSW-SRS-263** `[QA]` `IMPLEMENTED` `I`
CI shall run static analysis on the core library with MISRA C:2012 checks, with no findings against Mandatory or Required rules, and fail on any finding not covered by a documented deviation. *(#74)*
*Evidence: CI `static-analysis` job (cppcheck + `misra` addon, `--error-exitcode=1`); deviations in [misra-deviations.md](misra-deviations.md).*

**OBSW-SRS-264** `[QA]` `IMPLEMENTED` `I`
CI shall build the MSP430 target on every pull request and report its memory use.
*Evidence: CI `build-msp430` job (TI msp430-elf-gcc 9.3.1, pinned by SHA-256; linker enforces the 2 KB SRAM and 48 KB FRAM limits).*
