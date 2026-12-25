/**
 * @file task_monitor.c
 * @brief Task liveness monitor and the culprit record kept across a reset.
 */
#include "obsw/fdir/task_monitor.h"

#include <stddef.h>

#define TMON_RECORD_MAGIC 0x7A5C4D0EUL

/* Check word: ties the culprit to the magic, so random RAM contents after
 * power-on are not taken for a record. */
static uint32_t record_check(uint32_t culprit)
{
    return (~culprit) ^ TMON_RECORD_MAGIC;
}

int obsw_tmon_init(obsw_tmon_t *m, const uint32_t *deadlines,
                   const volatile uint32_t *counts, uint8_t n_tasks)
{
    if ((m == NULL) || (deadlines == NULL) || (counts == NULL)) {
        return OBSW_TMON_ERR_NULL;
    }
    if ((n_tasks == 0U) || (n_tasks > OBSW_TMON_MAX_TASKS)) {
        return OBSW_TMON_ERR_PARAM;
    }
    for (uint8_t i = 0U; i < n_tasks; i++) {
        if (deadlines[i] == 0U) {
            return OBSW_TMON_ERR_PARAM;
        }
    }

    for (uint8_t i = 0U; i < n_tasks; i++) {
        m->entries[i].last_count     = counts[i];
        m->entries[i].deadline_ticks = deadlines[i];
        m->entries[i].idle_ticks     = 0U;
    }
    m->n_tasks = n_tasks;
    m->culprit = OBSW_TMON_NONE;
    return OBSW_TMON_OK;
}

uint8_t obsw_tmon_check(obsw_tmon_t *m, const volatile uint32_t *counts)
{
    if ((m == NULL) || (counts == NULL)) {
        return OBSW_TMON_NONE;
    }
    if (m->culprit != OBSW_TMON_NONE) {
        return m->culprit;
    }

    for (uint8_t i = 0U; i < m->n_tasks; i++) {
        obsw_tmon_entry_t *e = &m->entries[i];
        uint32_t now         = counts[i];
        if (now != e->last_count) {
            e->last_count = now;
            e->idle_ticks = 0U;
        } else {
            e->idle_ticks++;
            if ((e->idle_ticks >= e->deadline_ticks) && (m->culprit == OBSW_TMON_NONE)) {
                m->culprit = (uint8_t)(i + 1U);
            }
        }
    }
    return m->culprit;
}

void obsw_tmon_record_set(volatile obsw_tmon_record_t *r, uint8_t culprit)
{
    if (r == NULL) {
        return;
    }
    r->culprit = culprit;
    r->check   = record_check(culprit);
    r->magic   = TMON_RECORD_MAGIC;
}

uint8_t obsw_tmon_record_take(volatile obsw_tmon_record_t *r)
{
    if (r == NULL) {
        return OBSW_TMON_NONE;
    }
    uint32_t culprit = r->culprit;
    bool valid = (r->magic == TMON_RECORD_MAGIC) && (r->check == record_check(culprit)) &&
                 (culprit != OBSW_TMON_NONE) && (culprit <= 0xFFU);
    r->magic   = 0U;
    r->culprit = 0U;
    r->check   = 0U;
    return valid ? (uint8_t)culprit : OBSW_TMON_NONE;
}
