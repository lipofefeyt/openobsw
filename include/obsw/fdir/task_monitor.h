/**
 * @file task_monitor.h
 * @brief Task liveness monitor and the culprit record kept across a reset.
 *
 * Each monitored task increments its own counter once per loop. The task
 * that owns the hardware watchdog calls obsw_tmon_check() once per tick
 * with those counters and kicks the hardware watchdog only while it
 * returns OBSW_TMON_NONE. A task whose counter has not moved for its
 * deadline (in monitor ticks) is reported, and the result is latched, so
 * the hardware watchdog then resets the board.
 *
 * Before stopping the kick, the caller stores the culprit with
 * obsw_tmon_record_set() in memory that survives the reset; after the
 * reset, obsw_tmon_record_take() returns it once (#174).
 *
 * Each counter has a single writer (its task) and the monitor only reads
 * it, so no lock is needed where a 32-bit read is atomic.
 */
#ifndef OBSW_FDIR_TASK_MONITOR_H
#define OBSW_FDIR_TASK_MONITOR_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBSW_TMON_OK        0
#define OBSW_TMON_ERR_NULL  -1
#define OBSW_TMON_ERR_PARAM -2

#define OBSW_TMON_MAX_TASKS 8U
#define OBSW_TMON_NONE      0U   /**< No task missed its deadline */

typedef struct {
    uint32_t last_count;     /**< Counter value at the last move     */
    uint32_t deadline_ticks; /**< Ticks allowed without a move       */
    uint32_t idle_ticks;     /**< Ticks since the counter last moved */
} obsw_tmon_entry_t;

typedef struct {
    obsw_tmon_entry_t entries[OBSW_TMON_MAX_TASKS];
    uint8_t n_tasks;
    uint8_t culprit; /**< OBSW_TMON_NONE, or 1-based index, latched */
} obsw_tmon_t;

/** Culprit record, placed by the caller in memory not cleared at reset. */
typedef struct {
    uint32_t magic;
    uint32_t culprit;
    uint32_t check;
} obsw_tmon_record_t;

/**
 * Initialise the monitor for n_tasks tasks.
 *
 * @param deadlines  Ticks each task may go without a counter move (each > 0).
 * @param counts     Current counter values, taken as the starting point.
 * @return OBSW_TMON_OK, OBSW_TMON_ERR_NULL, or OBSW_TMON_ERR_PARAM if
 *         n_tasks is 0 or above OBSW_TMON_MAX_TASKS, or a deadline is 0.
 */
int obsw_tmon_init(obsw_tmon_t *m, const uint32_t *deadlines,
                   const volatile uint32_t *counts, uint8_t n_tasks);

/**
 * Advance the monitor by one tick.
 *
 * @param counts  Current counter of each task, in the order given at init.
 * @return OBSW_TMON_NONE while every task is within its deadline, else the
 *         1-based index of the first task found late. Latched: once a task
 *         is reported, every later call returns it.
 */
uint8_t obsw_tmon_check(obsw_tmon_t *m, const volatile uint32_t *counts);

/** Store culprit (1..255) in the record. */
void obsw_tmon_record_set(volatile obsw_tmon_record_t *r, uint8_t culprit);

/**
 * Return the culprit stored in the record and clear it. Returns
 * OBSW_TMON_NONE if the record is not valid (power-on contents, or
 * nothing stored since the last take).
 */
uint8_t obsw_tmon_record_take(volatile obsw_tmon_record_t *r);

#ifdef __cplusplus
}
#endif

#endif /* OBSW_FDIR_TASK_MONITOR_H */
