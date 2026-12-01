# Porting to a new target

For integrators who bring openobsw up on a board or an emulator it does not
run on yet. The core library (`src/ccsds`, `src/tc`, `src/tm`, `src/pus`,
`src/fdir`, `src/aocs`, `src/time`) is portable C11 with no allocation and no
platform calls; a target adds the I/O, the main loop and the build. What each
existing target builds in is on the [Targets](targets.md) page.

## What a target provides

1. A UART (or pipe, or socket) behind `obsw_io_ops_t`.
2. A main loop, or tasks, that read frames, feed TCs to the dispatcher and
   send what the TM store holds.
3. Fault handlers that command SAFE.
4. A CMake toolchain file in `cmake/` and, if the sizes must shrink, a build
   profile.
5. An entry in `docs/targets.yaml` and a CI job.

## Platform I/O: `obsw_io_ops_t`

```c
typedef struct {
    int (*write)(const uint8_t *buf, uint16_t len, void *ctx);
    int (*read)(uint8_t *buf, uint16_t len, void *ctx);
    void *ctx;
} obsw_io_ops_t;
```

Lengths are `uint16_t`, not `size_t`, for 16-bit targets such as the MSP430.

| Platform | Implementation |
|---|---|
| Host sim | stdin / stdout |
| STM32H7 | USART3 (`src/hal/stm32h7/uart.c`) |
| ZynqMP | Cadence UART (`src/hal/zynqmp/uart.c`) |
| MSP430 | eUSCI_A0 UART (`src/hal/msp430/uart.c`) |

Under Renode the same UART drivers run against the emulated UART, which
Renode exposes as a TCP socket.

`write` and `read` return `OBSW_IO_OK` (0) or a negative `OBSW_IO_ERR_*`
code. `obsw_uart_init()` is called once, before the first read or write.

## Main loop

Two existing loops are short enough to copy from:
[`src/platform/zynqmp/main.c`](https://github.com/lipofefeyt/openobsw/blob/main/src/platform/zynqmp/main.c)
(bare metal, wire protocol v{{ OBSW_WIRE_PROTOCOL_VERSION }}, routes TC(17,1) and TC(8,1)) and
[`sim/main.c`](https://github.com/lipofefeyt/openobsw/blob/main/sim/main.c)
(every service). A FreeRTOS layout is on the [FreeRTOS](freertos-architecture.md)
page.

At start-up, in this order:

1. `obsw_tm_store_init()`. If more than one task enqueues TM, give the store a
   lock with `obsw_tm_store_set_lock()` ([TM store](architecture.md#tmstore-tm-ring-buffer)).
2. `obsw_fsm_init()` with the generated whitelist:
   `static const obsw_fsm_tc_entry_t wl[] = SRDB_SAFE_TC_WHITELIST;` and
   `SRDB_SAFE_TC_COUNT`.
3. The S1 context first, then the contexts of the services the target routes;
   each takes the TM store, the S1 context and `SRDB_APID_DEFAULT` as its TM
   APID.
4. The S5 safe-trigger list (`SRDB_SAFE_TRIGGER_IDS`), so the SRDB's
   safe-trigger events command SAFE ([Modes and FDIR](mode-fdir.md#s5-safe-trigger-coupling)).
5. The route table (APID `0xFFFF` routes any TC APID), then
   `obsw_tc_dispatcher_init(..., obsw_s1_dispatch_responder, &s1)` so a
   rejected TC is reported as TM(1,2), then
   `obsw_tc_dispatcher_set_gate(..., obsw_fsm_tc_gate, &fsm)`.

Each pass of the loop:

1. Read one frame. The TC body is a whole space packet (not a transfer
   frame); pass it to `obsw_tc_dispatcher_feed()`.
2. On a sensor frame, run the control law of the current mode
   (`obsw_fsm_mode()`): B-dot in SAFE, the PD controller in NOMINAL, nothing in
   STANDBY. Send the actuator frame.
3. Drain the TM store with `obsw_tm_store_dequeue()` and send each packet.
4. Send the end-of-tick byte `0xFF`.

Frame bytes and types are on the [Wire protocol](icd.md) page; a reader in
another language is in the
[integration guide](integration-guide.md#adding-the-wire-protocol-to-another-obsw).
Read the whole body of every frame, also one that is too long for the
buffer: a target that skips it parses the body as new frames (see
[Known limits](known-limits.md)).

## Trap handlers

Platform fault handlers are in `src/hal/arm/`. They are declared
`__attribute__((weak))`; the application overrides them with strong
definitions.

Each handler must:

1. Emit an `OBSW_S5_HIGH` event (if an S5 context is available).
2. Call `obsw_fsm_to_safe()`.
3. Halt (`while(1)`) or trigger a hardware reset, as mission policy says.

| Platform | File | Handlers |
|---|---|---|
| ARM Cortex-A (ZynqMP) | `src/hal/arm/trap_table_arm.c` | Undefined instruction, data abort, prefetch abort, stack overflow |
| MSP430 | `src/hal/arm/trap_table_msp430.c` | WDT expiry, vacant vector, system NMI |

## Build

- Toolchain: a file in `cmake/` (see `cmake/stm32h7-toolchain.cmake` and
  `cmake/aarch64-none-elf.cmake`), or a project in `targets/<board>/` that
  adds the core sources (see `targets/msp430-fr5969/CMakeLists.txt`).
- Sizes: the TM store, the TC frame buffer and the safe-trigger list are
  compile-time macros. A small target overrides them with `-D`, as the
  MSP430 profile does ({{ msp430.OBSW_TM_STORE_SLOTS }} slots ×
  {{ msp430.OBSW_TM_MAX_PACKET_LEN }} B); see
  [Mission configuration](mission-config.md#tm-store-sizing).
- SCID, VCID, APIDs and the S6 memory map are mission settings:
  [Mission configuration](mission-config.md).
- The SRDB header (`srdb_generated.h`) is generated at build time from
  `srdb/data/*.yaml`, so the build needs the Python `obsw-srdb` package.

## Declaring the target

Add the target to `docs/targets.yaml`: its tier, transport, route file and
the TCs it routes. `tools/gen_docs.py` fails CI if `tcs` differs from the
route table in that file, and the [Targets](targets.md) page is generated
from it. Add a build job to `.github/workflows/ci.yml`. The tier says how far
the evidence goes: a target that CI builds and only an emulator has run is
tier 3, "Builds in CI, emulator only".
