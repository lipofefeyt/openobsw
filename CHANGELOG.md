# Changelog

All notable changes to openobsw. Versions follow the release trains in the
README roadmap. Releases before v0.16 are described on the
[GitHub releases page](https://github.com/lipofefeyt/openobsw/releases).

## [Unreleased]

**Wire protocol v5** (#180): the actuator frame grows from 29 to 41 bytes
with the thruster force at the end. The sensor frame is unchanged.
Consumers that check the actuator frame length, or the protocol version in
the start-up banner, must update; the in-repo decoders,
`contrib/svf_protocol` and the ZynqMP image are updated.

### Added

- **Thruster burns on the host sim** (#180). TC(8,1) **function 5** starts
  a burn (args: duration [s], force x/y/z [N], float32 BE) and
  **function 6** stops it. The force goes out in the actuator frame (wire
  protocol v5) for the duration and then drops to zero; the last, partial
  tick is scaled so the impulse is exact. Refused with TM(1,2) `0x0005`: NaN
  or infinite values, non-positive duration, or a component above
  `thruster_max_force` (new S20 parameter `0x3021`, default 1 N). Refused
  with `0x0007` outside NOMINAL, and leaving NOMINAL ends a burn. The logic
  is a new core module, `aocs/thruster` (OBSW-SRS-209, OBSW-SRS-210,
  OBSW-SRS-248).
  - **S8:** the entry `check` callback added for #175 now returns a TM(1,2)
    failure code (0 = accept) instead of a bool, so a check can report
    `0x0007`. Not yet released, so no consumer is affected.

- **Commanded pointing in NOMINAL** (#175). NOMINAL used to point at nadir
  only: the host sim and ZynqMP recomputed the nadir target every step.
  TC(8,1) **function 4** (`OBSW_S8_FN_SET_POINTING`) now selects NADIR
  (args: `0`) or INERTIAL (args: `1` and a unit body-to-ECI quaternion,
  four big-endian float32), held until changed. A quaternion off unit
  length by more than 1e-3, NaN, or any other argument layout is refused
  with TM(1,2) `0x0005`. Entering SAFE returns to NADIR. With no command,
  behaviour is unchanged. The logic is a new core module, `aocs/pointing`,
  which also takes over the nadir computation the sim and ZynqMP each had a
  copy of (OBSW-SRS-206, OBSW-SRS-207).
  - **S8:** function table entries gain an optional `check` callback that
    refuses bad arguments with TM(1,2) `0x0005` before acceptance
    (OBSW-SRS-143). Existing tables are unaffected.
  - **SRDB:** parameters `aocs_pointing_mode` (`0x20B3`, NADIR/INERTIAL)
    and `aocs_target_q_w/x/y/z` (`0x20B4`–`0x20B7`); new HK set 8
    `aocs_pointing_hk` (mode, target quaternion, attitude error), enabled
    every 5 ticks on the host sim (OBSW-SRS-208).
  - `sim/adcs_harness.py --inertial W X Y Z --hold-s S` checks a commanded
    attitude in closed loop.

### Fixed

- **TMTC no longer busy-waits inside a frame** (#183, STM32H7 FreeRTOS).
  After a frame's first byte, TMTC read the rest by spinning on RXNE at
  priority 4, so FDIR could not kick the IWDG. A frame that stopped halfway,
  or the discard of a 65,535-byte frame (about 5.7 s at 115,200 baud), reset
  the board, and `watchdog_reset` reported no task. Every later byte is now
  awaited by blocking on the RXNE interrupt, with a 50 ms limit; a frame that
  stalls is abandoned, answered with one `0xFF` and counted in the new link
  statistic `frame_err`. The RX interrupt and the PUS task now give the task
  notification (it counts) instead of `eNoAction`, so a wake-up that arrives
  just before TMTC waits is not lost. New requirement OBSW-SRS-249;
  OBSW-SRS-247 and OBSW-SRS-312 updated.
  - `renode/test_framing.py`: new checks 5 (stalled frame) and 6
    (65,535-byte frame); its pings now carry a valid CRC (broken by #173).

- **TC packet CRC checked** (#173). The dispatcher now checks the 2-byte
  packet error control field (CRC-16/CCITT, init `0xFFFF`, big-endian, over
  the whole packet) before the mode gate and routing. A mismatch is rejected
  with the new TM(1,2) failure code **`0x0009`** (`OBSW_S1_FAIL_CHECKSUM`)
  and never reaches a handler. The CRC is no longer counted in
  `user_data_len`. `obsw_tc_packet_check()` checks it too, so S11 and S19
  refuse to store a corrupted TC. On STM32H7 FreeRTOS a TC with a bad CRC
  does not count as ground contact for the STANDBY timer. New requirement
  OBSW-SRS-066.

  **Breaking for ground tools:** every TC must now end with its CRC, and
  the data length field counts it. TCs without one are dropped as
  unparseable. The in-repo tools (`sim/wire_proto.py`, `renode/proto.py`,
  `sim/send_ping.py`, `sim/send_orbitfabric_event.py`, `tools/ping_uart.py`,
  `test/system`) are updated. OpenSVF's `PusTcBuilder` already adds the CRC;
  it reports `0x0009` as an unknown code until it names it.

  API: `OBSW_TC_ERR_CRC`, `OBSW_TC_REJECT_CRC` and `OBSW_TC_REJECT_MASK`
  are new. `OBSW_TC_REJECT_*` are now values of a 3-bit field, not
  independent bits.

- **Watchdog covers every task on STM32H7 FreeRTOS** (#174). FDIR used to
  kick the IWDG every 200 ms without checking anything else, so a hung AOCS,
  PUS, TMTC or Mode Manager task never reset the board. Now each of those
  tasks increments its own heartbeat counter once per loop, and FDIR kicks
  only while every counter has moved within its deadline: 1 s for TMTC, PUS
  and AOCS, 3 s for the Mode Manager. A late task is stored in `.noinit`
  RAM and the kick stops. After the reset, the new event
  **`watchdog_reset` (`0x0011`, TM(5,3))** follows `boot_complete` and names
  the task in one byte (1 TMTC, 2 PUS, 3 AOCS, 4 MODE, 0 none recorded).
  The logic is a new core module, `fdir/task_monitor` (OBSW-SRS-191), with
  unit tests; the target wiring is OBSW-SRS-192 and OBSW-SRS-193. Under
  Renode, `renode/test_task_watchdog_stm32h7.py` hangs each task (test
  build option `OBSW_TASK_HANG_TEST`, S8 function `0x7F01`) and checks the
  reset and the record; the Renode platform gains the STM32 IWDG model and
  the `.resc` a reset macro that reloads the image. Not yet tested on the
  board.

  SRDB: new event `0x0011`. API: `obsw_fdir_heartbeat()` and
  `obsw_fdir_task_t` (`task/fdir.h`), `obsw_tmon_*` (`fdir/task_monitor.h`).

## [v0.21] - Robustness

Fixes for the issues the documentation work found (#147 to #153), and for
the task stack overruns found while fixing them (#170). No change to the
wire protocol (still v4) or the SRDB content, and none to `sim/main.c`.
Two things change for consumers:

- **TM packet sequence counts** (#151): one sequence per TM store, in
  downlink order, instead of one per service context. Consumers that
  checked continuity per service must change; see the entry below.
- **New TM(1,2) failure code `0x0008`** (#152), busy: TC queue full, sent by
  STM32H7 FreeRTOS only. opensvf names it from its release after v1.4.0;
  earlier versions report it as an unknown code.

API: `obsw_pus_tm_build()` loses its `seq_count` argument;
`obsw_tm_store_set_lock()` and `obsw_tm_store_enqueue_parts()` are new.

### Added

- **Docs: values in prose come from source** (#137). Pages write
  `{{ OBSW_SENSOR_FRAME_LEN }}`, `{{ obsw.version }}` and similar instead of
  typed numbers. `tools/gen_docs.py` writes the values to
  `docs/_gen/values.json` from the headers and the MSP430 `CMakeLists.txt`,
  and an in-repo MkDocs hook (`tools/mkdocs_hooks.py`, no plugin) substitutes
  them; an unknown key fails the build. This fixed the LCD example on the
  cheatsheet, which still showed v0.18.0. README.md stays plain text for
  GitHub, so `gen_docs.py` checks its wire protocol version and frame sizes.
  On a release-tag build, links to repository files point at the tag, not at
  `main`. A PR template asks whether the docs and opensvf need updating.
- **Docs: pages per reader** (#138). *Porting to a new target* (integrators):
  the `obsw_io_ops_t` HAL, the start-up order and main loop every target
  follows, trap handlers, build profile and how to declare a target in
  `docs/targets.yaml`. *Modes and FDIR* (OBSW developers): the mode machine,
  TC whitelist, FDIR task, watchdog and S5 safe-trigger coupling, moved out of
  the architecture page, and a new note that S11 and S19 TCs pass the same
  mode gate. MISRA deviation counts re-measured at `5eda10f` (rule 15.5: 174
  to 179, no other change), with the command to repeat it; the scope line
  now names `src/ui`, which CI already checked.

### Changed

- Roadmap: v0.21 is Robustness; the Hardware loop train moves to v0.22.

### Fixed

- **Mode Manager and FDIR task stacks no longer overrun** (#170,
  OBSW-SRS-007, -054). On STM32H7 FreeRTOS, `obsw_pus_tm_build()` kept a
  1 KB packet buffer on the caller's stack. Each TM(5,x) mode event overran
  the Mode Manager's 1 KB stack into the TMTC task's TC buffer. Each
  TM(3,25) housekeeping report overran FDIR's 2 KB stack into the B-dot
  controller state. Neither was reported, because the overflow check only
  sees the last 16 bytes of a stack. The builder now hands its headers and
  data to the new `obsw_tm_store_enqueue_parts()`, which copies them straight
  into the store slot. Every task that sends TM uses about 1 KB less stack.
  The FreeRTOS architecture page has the measured budget.
- **Target UARTs stay in step, and a full TC queue is reported** (#152,
  OBSW-SRS-065, -247). On STM32H7 (FreeRTOS and superloop) and ZynqMP, a
  frame too long to keep (over 512 B, over 256 B on ZynqMP) was not read, so
  its body bytes were parsed as new frames; now the body is read and dropped,
  and every frame gets one `0xFF` (the superloop sent none for a bad length,
  ZynqMP none for a long frame). ZynqMP drains TM packets up to
  `OBSW_TM_MAX_PACKET_LEN` instead of 128 B, so a longer packet no longer
  blocks the TM store. On STM32H7 FreeRTOS a TC that finds the 4-deep queue
  to the PUS task full is rejected with TM(1,2) code `0x0008`
  (`OBSW_S1_FAIL_BUSY`, new) instead of being dropped without a report.
  Renode test: `renode/test_framing.py`.
- **TM packet sequence counts no longer repeat** (#151, OBSW-SRS-053). Every
  PUS service passed its own message counter as the CCSDS packet sequence
  count, so on every target TM on APID 0x103 repeated counts: a ping gave
  TM(1,1) and TM(17,2) both count 0. The TM store now assigns the count when
  a packet enters it, under its lock, so all services and FreeRTOS tasks
  share one sequence in downlink order; a packet the store has no room for
  still takes a count, so the loss shows as a gap. `obsw_pus_tm_build` loses
  its `seq_count` argument. The PUS message type counter stays per service
  context (Known limits). A consumer that checked continuity per service
  with the packet sequence count must use the PUS message type counter
  (bytes 9 and 10, 16 bits, per service context) or check the whole APID.
- **`pytest test/system srdb/tests` runs in one go** (#153). The system test
  imported its helpers with `from conftest import ...`, which resolves to
  whichever `conftest.py` pytest loaded first; with `srdb/tests` in the run
  that was the SRDB one, and collection failed. The stream builder, output
  parser and constants moved to `test/system/obsw_systest.py`;
  `conftest.py` keeps only the marker and fixtures. Removed from Known limits.
- **STM32H7 FreeRTOS: the TM store is locked between its writers** (#150,
  OBSW-SRS-052). The PUS, FDIR and Mode Manager tasks enqueue into one
  store, and a priority-3 write could interrupt the Mode Manager's in the
  middle. The store takes an optional nesting lock/unlock pair
  (`obsw_tm_store_set_lock`) around every enqueue and dequeue; the FreeRTOS
  build passes `taskENTER_CRITICAL`/`taskEXIT_CRITICAL`. Other targets are
  unchanged. Tested under Renode; not yet on the board.
- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- **ZynqMP start-up: aligned stack, fatal exceptions reported** (#160).
  `startup.S` set SP to `0x0FFFFFFF`, which is not 16-byte aligned; it now
  uses `__stack_top` (`0x10000000`) from `zynqmp.ld`. A vector table is
  installed at the starting exception level: any exception prints
  `[OBSW] FATAL: exception vector N ESR=... ELR=... FAR=...` on the UART,
  from its own stack in `.bss`, and halts. Before, an exception branched to
  empty memory at `0x200` and the target went silent.
- **ZynqMP no longer hangs in NOMINAL** (#147). `sqrtf()` in
  `src/platform/zynqmp/libc_shim.c` was `__builtin_sqrtf()`, which GCC
  lowers to a call to `sqrtf`, that is, to itself. Unoptimised builds
  recursed until the stack overwrote the image on the first NOMINAL tick;
  optimised builds (the CI artifact) would loop forever on a negative
  argument. `sqrtf()` and `sqrt()` now use the `fsqrt` instruction.
  `renode/test_nominal_aocs_zynqmp.py` passes steps 1 to 5 with both builds.
- **`contrib/svf_protocol`: `svf_init()` prints the start-up banner.** It
  had a TODO body, so OpenSVF logged "no obsw_sim start-up banner" and did
  not check the wire protocol version. The banner goes through a new
  platform hook, `svf_io_debug()`: stderr in `platform/linux_stdio.c`, the
  UART in `platform/zynqmp_uart.c`.
- **CI: the ZynqMP toolchain install no longer fails on one bad download**
  (#144). The `build-zynqmp` job caches the Arm aarch64-none-elf 12.3.rel1
  toolchain, retries the download, and checks it against a pinned SHA-256,
  as the MSP430 job already does.

### Known limits

See the [Known limits](https://openobsw.readthedocs.io/en/v0.21/known-limits/)
page of this release. #150 still needs its board check; the TM store lock
and the stack fix are shown under Renode only.

## [v0.20] - Documentation

The documentation release: a versioned site on Read the Docs,
[openobsw.readthedocs.io](https://openobsw.readthedocs.io/), whose reference
pages are generated from the sources and checked in CI. No change to the
flight code, the wire protocol (still v4) or the SRDB content; opensvf
needs no change to move its pin to this tag.

### Added

- **Documentation site** (#135): mkdocs-material on Read the Docs, one
  version per release tag from v0.20, plus `latest` for `main`. Sections:
  Getting started, Concepts, Reference, Known limits, Releases. Toolchain
  pinned in `docs/requirements.txt` (mkdocs 1.6.1, Material 9.8.2), no
  mkdocs plugins.
- **Generated reference pages** (#136), written by `tools/gen_docs.py`
  before each build:
  - Wire protocol (ICD) from `sim/sensor_inject.h`, including the behaviour
    of each target (reply order, limits, what it ignores) and the MSP430's
    own framing;
  - SRDB parameters, events, telecommands and HK sets from `srdb/data/`;
  - requirements traceability from `docs/SRS.md` and the tests;
  - Targets: support tier per target, features with the kind of evidence
    (CI, local Renode, bench, none) and the test that shows each, and the
    routed TCs, from the hand-kept `docs/targets.yaml`.
- **Known limits page** (#138): what this release does not do or has not
  shown, per target, with its issue.
- **CI checks** (`docs` job, on every PR): strict mkdocs build, external link
  check (lychee), and `gen_docs.py`, which fails when
  `contrib/svf_protocol/obsw_svf_protocol.h`, `renode/proto.py` or
  `sim/wire_proto.py` disagree with `sim/sensor_inject.h`, when a target's
  TC list in `docs/targets.yaml` differs from its route table, or when a
  test it cites does not exist.
- **CI jobs** `aarch64-sim` (cross-build, ctest and `test/system` under
  `qemu-aarch64`) and `build-stm32h7-freertos` (the FreeRTOS image; the
  existing STM32H7 job builds the superloop).
- Renode test `renode/test_hk_interval_stm32h7.py`: S3 housekeeping
  intervals on the STM32H7 FreeRTOS build, measured from TM time (#51).
- SRDB test pinning TC APID `0x010` and TM source APID `0x103` (#140).

### Changed

- `srdb/data/spacecraft.yaml`: `apid_default` (0x103) is documented as the
  TM source APID, not a TC address; every TC stays on `0x010`, and routes
  keep the `0xFFFF` wildcard (#140).
- README, `architecture.md`, `freertos-architecture.md` and
  `integration-guide.md`: stale facts corrected (layer model without
  transfer frames, five FreeRTOS tasks, FDIR timing, B-dot high-pass
  filter, STM32H7 clock, MSP430 UART, targets by tier); OpenSVF setup now
  links OpenSVF's own docs.
- `sim/sensor_inject.h`: per-field comments with units (comments only).
- SRDB descriptions: em-dashes replaced (text only).
- `cmake/aarch64-linux-gnu.cmake` also finds `aarch64-linux-gnu-gcc`.
- Roadmap: v0.20 is Documentation; the Hardware loop train moves to v0.21.

### Fixed

- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- `renode/test_ping_stm32h7.py` parses through a leading end-of-tick byte
  and fails when TM(1,1), TM(17,2) or TM(1,7) is missing; it passed with 0
  packets before (#114). TCs confirmed on both STM32H7 images in Renode
  (#106).
- Comments in `tc/dispatcher.h` (input is a space packet) and
  `hal/stm32h7/uart.c` (USART3 on HSI 64 MHz, BRR 556).

### Known limits

See the [Known limits](https://openobsw.readthedocs.io/en/v0.20/known-limits/)
page of this release. New issues from the documentation work: #147 to #153.

## [v0.19] — Recovery evidence

### Added

- **Wire protocol v4** (#122): the sensor frame gains an OBC thermal input,
  `int16 obc_temperature_raw` (SRDB raw counts) and `uint8 thermal_valid`,
  after `sim_time` (47 → 50 bytes). When valid, the host sim writes it into
  `obc_temperature` (S20 `0x0001`) before the tick's S12 check and HK, so a
  simulator can raise and clear a thermal anomaly in any mode, SAFE included,
  where TC(20,1) is gated (OBSW-SRS-246). The host sim exits with status 2 on
  a sensor frame of any other length, naming a v3 sender (OBSW-SRS-245);
  ZynqMP and the STM32H7 superloop ignore such frames. All banners print the
  protocol version (`[OBSW] Host sim started (wire protocol v4).`).
  **Breaking for SVF senders:** opensvf must send the 50-byte frame (opensvf
  #194) before it can pin this release.
- Host sim reports mode transitions as S5 events, like the FreeRTOS Mode
  Manager: `safe_mode_entry` (`0x0002`, HIGH), `standby_entry` (`0x0004`) and
  `nominal_entry` (`0x0005`), with the TC or in the tick that changed the
  mode (OBSW-SRS-190). SRDB: event `0x0003` `safe_mode_exit`, which no target
  ever emitted, is removed, and `safe_mode_entry` no longer declares a
  `trigger_source` auxiliary byte that no target sent.
- STM32H750 LCD dashboard: fixed 26×10 layout with mode, OBT, reset cause,
  TC/TM link counters, last TM and event, AOCS law, magnetometer field and
  commanded dipole, uptime and watchdog count. The core formatter
  (`obsw/ui/dashboard.h`, OBSW-SRS-310..313) is host unit-tested; the LCD
  renderer redraws only changed cells.
- LEOP autonomy timer as a core module (`fdir/standby_timer.h`,
  OBSW-SRS-187..189): STANDBY → SAFE after `standby_safe_timeout` seconds
  without ground contact (new SRDB parameter `0x0008`, S20-tunable on
  STM32H7, default 300 s, `0` = immediately). Any well-formed TC restarts
  the countdown, which the old hard-coded 300 s timer never did. STM32H7
  build option `OBSW_STANDBY_SAFE_TIMEOUT_S` sets the initial value (#111).
- STM32H7 build options `OBSW_UART_ASCII_DEBUG` and `OBSW_LCD_KEEPALIVE`
  (both default OFF).
- STM32H7 FreeRTOS: S12 monitoring now commands SAFE, as on the host sim. A
  HIGH monitoring event on the SRDB safe-trigger list moves the Mode
  Manager's FSM to SAFE from the FDIR tick (OBSW-SRS-295). The Mode Manager
  makes its own transitions inside a critical section so the two writers
  cannot interleave, and a recover-to-NOMINAL request pending from before
  the fault is discarded. `renode/test_s12_safe_stm32h7.py` (`renode-test-s12-safe`).

### Changed

- S20 tables take each parameter's type from the generated
  `SRDB_PARAM_<NAME>_S20_TYPE`. `obc_temperature` (`int16` in the SRDB) is
  now signed in the host sim, so S12 limits work on negative raw values; it
  was compared as unsigned before.
- STM32H7 default build keeps USART3 binary-only: FDIR debug markers and
  `# TM(s,ss)` labels are behind `OBSW_UART_ASCII_DEBUG`.
- ST7735R wake sequence is one register table shared by all wake paths.
- TMTC's 8-entry TM log replaced by saturating link statistics.
- Dev setup: the devcontainer and native WSL2 no longer fight over one
  Python venv. `scripts/env.sh` selects `.venv` (devcontainer, plain Linux)
  or `.venv-wsl` (WSL2); `host-build` refuses a `build/` configured from the
  other environment instead of looping.

### Fixed

- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- The 4-byte time field of every TM packet was always zero: each service
  context has a `timestamp` the caller is meant to keep current, and no
  target did. The host sim and the STM32H7 FreeRTOS tasks now stamp it with
  OBT seconds before they report (OBSW-SRS-153), so events and verification
  reports carry on-board time, not only HK set 3's `obc_obt`.
- STM32H7 FreeRTOS FDIR hard-coded three safe-trigger events and missed
  `watchdog_expiry` (`0x0010`), which the SRDB also marks. All targets now
  load the generated `SRDB_SAFE_TRIGGER_IDS` through the new
  `obsw_s5_set_safe_triggers()`, which never writes past the list; the build
  fails if the SRDB list outgrows `OBSW_S5_MAX_SAFE_TRIGGERS`.
- STM32H750 LCD went black ~0.5 s after every boot: the backlight on PE10
  is active-low and the driver drove it HIGH as "on". This was previously
  attributed to an ST7735R power-supervisor reset; the 200 ms FDIR re-wake
  that worked around it is now `OBSW_LCD_KEEPALIVE`, default OFF. `main()`
  clears the stale picture before turning the backlight on.
- STM32H7 reset cause used the wrong RCC_RSR bit positions (off by one or
  two), so a power-on read as "Software", the NRST button as "BOR" and a
  software reset as "IWDG". Now uses the RM0433 positions, verified on the
  bench (NRST button reads 0x00460000 = PINRSTF | CPURSTF).
- LCD title and boot banners showed the SRDB data version (0.1.0) as the
  openobsw version; the software version (0.7.0 in `obsw.h` and CMake) was
  stale too. `include/obsw/version.h` is now the single source (0.18.0),
  CMake reads `project(VERSION)` from it, and the banners print both (#117).
- LCD showed stale lines: the console was re-initialised every second
  without clearing the screen.
- SRDB limit events (`0x0020`, `0x0021`, `0x0050`, `0x0051`) declared `uint16`
  or `int16` auxiliary data, but they are raised by S12, which sends the
  monitored value as a big-endian float32. They now declare `value: float32`;
  the generated header gains `SRDB_EVENT_<NAME>_AUX_LEN` and the build checks
  it against `OBSW_S12_EVENT_AUX_LEN`.

## [v0.18] — Service parity with OpenSVF

### Added

- TC(3,3) delete housekeeping sets created by TC(3,1), all or nothing;
  freed slots and parameter storage are reused (#91).
- SRDB repeated TC arguments: a last argument with `count_from` repeats N
  times and is exported to XTCE as an `ArrayArgumentType` sized by the
  count argument. TC(3,1) and TC(3,3) are now in `telecommands.yaml` (#92).
- PUS S11 time-based scheduling: TC(11,4) inserts a CUC-4,2-tagged TC,
  released at OBT through the normal dispatcher (SAFE gate and S1 reports
  apply at release); TC(11,5)/(11,6) delete, TC(11,17)/(11,18)
  enable/disable. `obsw_tc_packet_check()` validates stored TCs for S11
  and S19.
- PUS S12 on-board monitoring: TC(12,1)–(12,5), limit checks on S20
  parameters each control tick, S5 events on entering an out-of-limit
  state, latched until back in range. Routed on the host sim and STM32H7
  FreeRTOS; wire format matches opensvf's `PusService12`.
- PUS S19 event-action: TC(19,1)–(19,5) link an S5 event to a stored TC,
  dispatched on the next tick through the normal dispatcher (SAFE gate and
  S1 reports apply). S5 gains an optional per-event hook.
- S20 parameters carry their type (`OBSW_S20_U32`, `_I32`, `_F32`);
  `obsw_s20_find()` and `obsw_s20_as_float()` accessors.

### Changed

- MISRA C:2012 Advisory rules 12.1 (explicit precedence) and 13.3
  (increment side effects) are now enforced at zero in the core; 69 sites
  rewritten with no behaviour change.

### Fixed

- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- Boot-time HK sets did not match their SRDB layout, so the generated XTCE
  mis-decoded them: `nominal_hk` (SID 1) and `fdir_hk` (SID 2) on the host
  sim and MSP430, and the first `fdir_hk` field on STM32H7 FreeRTOS (sent as
  4 bytes, defined as 2). Widths now come from the SRDB
  (`SRDB_HK_<SET>_SIZES`, `obsw_s3_bind_sizes()`), counts are checked at
  compile time, and a system test decodes every sim set against the SRDB.
  The MSP430 no longer sends SID 1, whose temperature and voltages it does
  not measure.
- Host sim: TM produced in a sensor tick (housekeeping, S12 events) was
  only written after the next frame. It now leaves before that tick's
  end-of-tick marker.

## [v0.17] — Qualification baseline

### Added

- `docs/SRS.md`: software requirements (OBSW-SRS-NNN) with area, status and
  verification method.
- Test traceability: C tests carry `@verifies` tags, Python tests
  `@pytest.mark.requirement`; `tools/trace.py` fails CI on untested
  requirements or unknown IDs, checks `libobsw.a` for allocator calls and
  writable globals, and publishes the matrix as a CI artifact.
- `test/system`: pytest suite driving `obsw_sim` over wire protocol v3
  (framing, SAFE gate, TM(1,2) codes, S6, S9, HK encoding, TC(3,1), S8 modes).
- SRDB loader tests.
- `OBSW_ENABLE_COVERAGE` CMake option and a CI coverage gate: core library
  line coverage below 90% fails the build; HTML report kept as an artifact.
- MSP430FR5969 build in CI on every pull request, with a FRAM/SRAM usage
  report; the TI toolchain is pinned by SHA-256 and cached.
- Static analysis in CI: cppcheck with the MISRA C:2012 addon on the core
  library. Required rules are at zero; Advisory deviations are documented in
  `docs/misra-deviations.md` (#74).

### Fixed

- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- TC(8,1) with an argument length larger than the TC carries was passed to
  the function callback; it is now rejected with TM(1,2) `0x0005`.
- Malformed user data in S3 enable/disable, S8 and S20 now reports `0x0005`
  (was `0x0003`), consistent with S6, S9 and TC(3,1).
- `obsw_adcs_set_target()` stored a zero-norm target, which silently
  stopped attitude control in NOMINAL. It now returns `bool` and keeps the
  previous target.

### Changed

- Core library brought to MISRA C:2012 Required-rule compliance: braced
  bodies, explicit `(void)` on ignored results, explicit Boolean tests and
  typed operands. No behaviour change.

## [v0.16] — Tell the truth

Consolidates the untagged v0.12–v0.15 work and makes the documentation match
what each build does.

### Breaking changes

- **TM(3,25) parameters are big-endian** (#82). They used to go out in host
  byte order (little-endian on every target). Ground decoders that used
  `'<f'` / `'<I'` for HK must switch to `'>'`. opensvf already decodes
  big-endian, so it now reads `obc_obt` and `obc_reset_count` correctly.
- **SAFE/STANDBY whitelist enforced on every target** (#86). The host sim and
  ZynqMP used to accept every TC in SAFE. Only TC(17,1), (8,1), (9,128) and
  (20,3) are now accepted until TC(8,1) function 1 commands NOMINAL.
- **Rejected TCs produce TM(1,2)** (#80). Codes: `0x0002` unknown service,
  `0x0003` unknown subservice, `0x0007` not allowed in the current mode.
  The FreeRTOS build used to report mode-gated TCs as `0x0001`.
- `obsw_s6_ctx_t` needs a region table; without one every S6 TC is rejected.

### Added

- PUS S9: TC(9,128) set on-board time, CUC-4,2 OBT with drift-free
  sub-millisecond accumulation (#73).
- S6 memory regions: ground addresses map through a table with READ/WRITE
  access; out-of-range requests get TM(1,2) `0x0006`. S6 is routed on the
  host sim (4 KB patch RAM at `0x0`, matching opensvf) and STM32H7 FreeRTOS
  (patch RAM plus read-only flash for image CRC checks).
- TC(3,1): define a housekeeping set at run time from S20 parameter IDs;
  routed on the host sim and STM32H7 FreeRTOS.
- Dispatcher acceptance gate (`obsw_tc_dispatcher_set_gate`) and
  `obsw_s1_dispatch_responder`; one SAFE whitelist generated from
  `safe_allowed` in `srdb/data/telecommands.yaml`.
- AOCS: B-dot harness and orbit SRDB parameters (v0.12), NOMINAL PD
  harness and S20 config contract (v0.13), nadir-pointing LVLH target
  (v0.14), AOCS state HK and ZynqMP nadir parity (v0.15).
- B-dot washout high-pass filter on dB/dt, `bdot_hpf_tau` (0x20A3,
  default 15 s), retunable by TC(20,1) (#70; opensvf-kde validation open).
- ZynqMP: S8 mode transitions and NOMINAL AOCS Renode test.
- STM32H750: I2C1 HAL and QMC5883L magnetometer driver; FDIR-owned S3 sets
  and ST7735R power-supervisor keepalive.
- SRDB additive composition and materialization for external build input;
  OrbitFabric event materialization in the host sim.
- `OBSW_WERROR` CMake option; CI builds with `-Werror`, runs SRDB pytest,
  keeps target binaries for 90 days and runs monthly.
- `scripts/setup-workspace.sh`: idempotent toolchain setup for the dev
  container (gh, clang tools, cross toolchains, TI msp430-gcc, Renode).

### Fixed

- **SRDB CSV round trip keeps every description** (#149, OBSW-SRS-224). The
  export dropped the descriptions of telecommand arguments (16 today) and
  of event auxiliary data (4). They now go in two new columns,
  `telecommands.csv` `parameter_descriptions` and `events.csv`
  `auxiliary_descriptions`, as JSON arrays, so any text survives. CSVs
  without those columns still import. The round-trip test now compares the
  whole model.
- **`renode/test_ping_zynqmp.py` can fail** (#148). It used its own parser
  and always exited 0, also when nothing answered. It now uses
  `renode/proto.py` like `test_ping_stm32h7.py`, waits up to 6 s for
  TM(1,1), TM(17,2) and TM(1,7), and exits 1 if any is missing or Renode is
  not reachable.
- TC(6,2) could read up to 64 KB past the end of the TC buffer.
- PUS task stack on FreeRTOS raised to 4 KB so a full TC(6,9) dump fits.
- ADCS error-quaternion sign; Renode PUS gate offsets and EOT parsing;
  weak `USART3_IRQHandler` so the non-FreeRTOS STM32H7 build links.
- SRDB composition test fixtures no longer collide with base HK set IDs.

### Documentation

- README rewritten: targets with the evidence behind each, routed services
  per target, test and coverage figures, release-train roadmap. "Flight-grade"
  replaced by "flight-oriented".
- `docs/mission-config.md`: S6 memory map and SAFE whitelist sections.
