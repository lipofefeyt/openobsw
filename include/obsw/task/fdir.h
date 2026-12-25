#ifndef OBSW_TASK_FDIR_H
#define OBSW_TASK_FDIR_H

#include "obsw/tm/store.h"
#include "obsw/pus/s3.h"
#include "obsw/ui/dashboard.h"

/*
 * Tasks FDIR watches before each IWDG kick (#174). The value is the culprit
 * reported in the watchdog_reset event (SRDB 0x0011) after the reset.
 */
typedef enum {
    OBSW_FDIR_TASK_TMTC = 1,
    OBSW_FDIR_TASK_PUS  = 2,
    OBSW_FDIR_TASK_AOCS = 3,
    OBSW_FDIR_TASK_MODE = 4,
} obsw_fdir_task_t;

/*
 * Initialise the FDIR task.
 *
 * FDIR owns the S3 housekeeping context and ticks it every second.
 * PUS task registers TC(3,5)/(3,6) routes via obsw_fdir_get_s3_ctx(),
 * which must be called after obsw_fdir_task_init().
 *
 * FDIR is a fault-only responder. It:
 *   - Initialises the STM32H7 IWDG (4 s timeout) and kicks it every 200 ms,
 *     but only while TMTC, PUS, AOCS and MODE each call obsw_fdir_heartbeat()
 *     within their deadline; a late task is recorded and reported at the
 *     next boot as TM(5,3) watchdog_reset
 *   - Emits TM(5,1) BOOT_COMPLETE on its first tick
 *   - Reports POWER and TEMPERATURE faults via S5; S5 HIGH events with
 *     matching trigger IDs call obsw_fsm_to_safe() on the Mode Manager's FSM
 *   - Shows the status dashboard on the LCD (mode, OBT, link, AOCS)
 *   - Ticks S3 HK sets: SID 2 (FDIR health), SID 7 (AOCS B-dot sensor/actuator)
 *
 * The mode FSM is owned by the Mode Manager task (obsw_mode_get_fsm()).
 * Call after obsw_mode_task_init().
 */
void          obsw_fdir_task_init(obsw_tm_store_t *tm_store);
obsw_s3_ctx_t *obsw_fdir_get_s3_ctx(void);

/* Record the cause of the last reset for the LCD dashboard and the
 * watchdog_reset event (from main(), before the scheduler starts). */
void          obsw_fdir_set_reset_cause(obsw_dash_reset_t cause);

/* Called by each watched task once per loop iteration. */
void          obsw_fdir_heartbeat(obsw_fdir_task_t task);

#ifdef OBSW_TASK_HANG_TEST
/* Test only: the task's next obsw_fdir_heartbeat() blocks forever. */
void          obsw_fdir_test_hang(obsw_fdir_task_t task);
#endif

#endif /* OBSW_TASK_FDIR_H */
