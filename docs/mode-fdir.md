# Modes and FDIR

How openobsw decides what it may do. The mode machine has three states; the
mode gates which TCs run and which control law the
[AOCS](architecture.md#aocs) uses. FDIR detects
faults and commands SAFE. The FreeRTOS task layout is on the
[FreeRTOS](freertos-architecture.md) page, the events that command SAFE on the
[Events](srdb/events.md) page.

## Three-state FSM: `fdir/fsm.h` and `task/mode.h`

The mode FSM has three states. All state is caller-owned. On FreeRTOS the
Mode Manager task (`task/mode.h`) is the only owner of the FSM instance.

```mermaid
stateDiagram-v2
    [*] --> STANDBY : obsw_fsm_init()
    STANDBY --> SAFE : no ground contact for standby_safe_timeout (default 300 s)
    SAFE --> NOMINAL : obsw_mode_request_nominal() [TC(8,1) fid=1]
    NOMINAL --> SAFE : obsw_mode_request_safe() [TC(8,1) fid=2, or a safe-trigger event]
    SAFE --> STANDBY : obsw_mode_request_standby() [TC(8,1) fid=3]
    NOMINAL --> STANDBY : obsw_mode_request_standby() [TC(8,1) fid=3]
```

**STANDBY** is the boot state. AOCS is off; only whitelisted TCs are
accepted, as in SAFE. LEOP autonomy (`fdir/standby_timer.h`,
OBSW-SRS-187..189): if no ground contact arrives within
`standby_safe_timeout` seconds (SRDB `0x0008`, default 300, `0` = at once)
the Mode Manager commands SAFE, so detumbling starts even when the first pass
is missed. Any well-formed TC, accepted or rejected, restarts the countdown.
On the STM32H7 the value is an S20 parameter read every second (TC(20,1)
applies immediately, from SAFE or NOMINAL, since STANDBY only allows
TC(20,3)); its initial value is the build option
`OBSW_STANDBY_SAFE_TIMEOUT_S`, for example `-DOBSW_STANDBY_SAFE_TIMEOUT_S=30`
for a bench demo. The host sim starts in SAFE and skips STANDBY.

**SAFE** is the fault-containment mode. Only B-dot runs (magnetometer and
magnetorquers). Only whitelisted TCs are accepted.

**NOMINAL** is the full-operations mode. PD quaternion control runs with the
star tracker, gyro and reaction wheels.

**Entry and exit hooks** are mission-defined function pointers in
`obsw_fsm_config_t`, for example a safe beacon on entry to SAFE. Neither
hook is mandatory.

**TC whitelist.** In SAFE and STANDBY every other TC is rejected with TM(1,2)
code `0x0007`. The gate (`obsw_fsm_tc_gate`, then `obsw_fsm_tc_allowed()`)
runs before routing. The whitelist is `SRDB_SAFE_TC_WHITELIST`, generated
from `safe_allowed: true` in `srdb/data/telecommands.yaml`; see the
[Telecommands](srdb/telecommands.md) page.

TCs that run later go through the same gate. S11 releases its time-tagged
TCs and S19 its event actions by feeding them to the same dispatcher
(`obsw_tc_dispatcher_feed`), so a stored TC cannot do in SAFE or STANDBY what
a TC from the ground cannot.

**Mode Manager API** (`include/obsw/task/mode.h`, FreeRTOS):

```c
void obsw_mode_task_init(obsw_tm_store_t *tm_store);
obsw_fsm_ctx_t *obsw_mode_get_fsm(void);
void obsw_mode_request_nominal(void);   /* called by S8 fid=1 handler */
void obsw_mode_request_safe(void);      /* called by S8 fid=2 handler */
void obsw_mode_request_standby(void);   /* called by S8 fid=3 handler */
```

Requests are `volatile bool` flags that the Mode Manager polls every second.
Since #128 it applies them inside a critical section and reads the mode
inside it, because FDIR (higher priority) can command SAFE directly through
S12 monitoring.

## FDIR task: `task/fdir.h` (FreeRTOS)

FDIR is a fault responder. It does not own the FSM; it reaches the Mode
Manager's FSM through the S5 context when an event on the safe-trigger list
is raised.

- **200 ms sub-tick:** kicks the hardware IWDG.
- **1 s full tick:** advances on-board time, runs the S12 limit checks
  (`obsw_pus_s12_check()`, which raises the limit events and, for events on
  the safe-trigger list, commands SAFE), ticks S3 housekeeping and redraws
  the LCD dashboard.

API: `obsw_fdir_task_init()`, `obsw_fdir_get_s3_ctx()` (the PUS task routes
TC(3,x) to this context) and `obsw_fdir_set_reset_cause()` (reset cause for
the dashboard).

## Watchdog: `fdir/watchdog.h`

Software countdown watchdog, with no dependency on OS timers.

```
Control cycle:
  obsw_wd_kick(&wd)    called by the monitored task
  obsw_wd_tick(&wd)    called once per cycle after all kicks

  If kicked:  countdown reloaded to timeout_ticks
  If not:     countdown decrements
  At zero:    expire_cb() fired once (latched, no repeat)
```

Typical wiring to the FSM:

```c
static void on_wd_expiry(void *ctx)
{
    obsw_s5_report(&s5, OBSW_S5_HIGH, EVENT_WD_EXPIRY, NULL, 0);
    obsw_fsm_to_safe((obsw_fsm_ctx_t *)ctx);
}

obsw_wd_init(&wd, 10, on_wd_expiry, &fsm);
```

The host sim kicks the watchdog every tick and never ticks it down, so it
cannot raise `watchdog_expiry`; the MSP430 loop ticks it.

## S5 safe-trigger coupling

`obsw_s5_ctx_t` carries an optional FSM pointer and a static list of
`safe_trigger_ids`. If an `OBSW_S5_HIGH` report is emitted with a matching
event ID, `obsw_fsm_to_safe()` is called:

```c
static const uint16_t ids[] = SRDB_SAFE_TRIGGER_IDS;   /* generated from events.yaml */
s5.fsm = (struct obsw_fsm_ctx *)&fsm;
(void)obsw_s5_set_safe_triggers(&s5, ids, SRDB_SAFE_TRIGGER_COUNT);
```

The host sim, the MSP430 target and the FreeRTOS tasks load the generated
list this way, so the events that command SAFE are the SRDB's
`safe_trigger: true` events (see [Events](srdb/events.md)). Each site has a
`_Static_assert` that the list fits `OBSW_S5_MAX_SAFE_TRIGGERS`; the MSP430
build sets it to 4, exactly the current SRDB count.

With `fsm` NULL, S5 only reports.

## Event auxiliary data

TM(5,x) application data is the event ID (2 bytes) followed by the event's
auxiliary data, declared per event in `srdb/data/events.yaml`. The limit
events (`power_fault_3v3`, `power_fault_5v`, `temperature_soft_limit`,
`temperature_hard_limit`) are raised by S12 monitoring, and S12 always sends
the monitored value as one big-endian IEEE 754 float32, whatever the
parameter's own type: `obc_temperature` raw 1300 arrives as `1300.0`. Their
SRDB entries declare `value: float32` accordingly. The generated header
carries `SRDB_EVENT_<NAME>_AUX_LEN`, and the host sim and the FreeRTOS PUS
task fail to compile if one of these differs from `OBSW_S12_EVENT_AUX_LEN`.
An event ID bound through TC(12,3) that the SRDB defines with another layout
is still sent with the float32 value.

## FDIR event flow (FreeRTOS)

```mermaid
flowchart TD
    WD["IWDG kick (FDIR, every 200 ms)"]
    S12["S12 limit event on the safe-trigger list\n(FDIR full tick)"]
    TC81_1["TC(8,1) fid=2\nground command to SAFE"]
    TC81_2["TC(8,1) fid=1\nground command to NOMINAL"]

    S12 --> SAFE["obsw_fsm_to_safe() via s5.fsm"]
    TC81_1 --> SAFERQ["obsw_mode_request_safe()"]
    SAFERQ --> MM["Mode Manager task\napplies the transition"]
    SAFE --> MM
    MM --> HOOK["on_enter_safe / on_exit_safe hook"]
    MM --> TM["mode event TM(5,x)"]

    TC81_2 --> NOMRQ["obsw_mode_request_nominal()"]
    NOMRQ --> MM

    WD --> IWDG["hardware IWDG reloaded\n(prevents MCU reset)"]
```
