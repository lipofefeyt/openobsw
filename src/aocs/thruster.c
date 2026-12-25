/**
 * @file thruster.c
 * @brief Commanded thruster burns: a body-frame force held for a duration.
 */
#include "obsw/aocs/thruster.h"
#include "obsw/util/bytes.h"

#include <math.h>
#include <stddef.h>

/* TM(1,2) codes, as in pus/s1.h (kept local: aocs does not depend on pus) */
#define FAIL_ILLEGAL_APP_DATA 0x0005U
#define FAIL_MODE_GATED       0x0007U

/* Burn time below this is treated as finished (float rounding of dt sums) */
#define REMAINING_EPS_S 1.0e-6f

/* Big-endian IEEE 754 float32, through a union as in S20 */
static float be_f32(const uint8_t *p)
{
    union {
        uint32_t u;
        float f;
    } v;
    v.u = obsw_be32(p);
    return v.f;
}

static bool allowed_now(const obsw_thruster_ctx_t *t)
{
    return (t->allowed == NULL) || t->allowed(t->allowed_ctx);
}

void obsw_thruster_init(obsw_thruster_ctx_t *t, float max_force, obsw_thruster_allowed_fn_t allowed,
                        void *allowed_ctx)
{
    if (t == NULL) {
        return;
    }
    t->max_force   = max_force;
    t->allowed     = allowed;
    t->allowed_ctx = allowed_ctx;
    obsw_thruster_stop(t);
}

uint16_t obsw_thruster_check_start(const obsw_thruster_ctx_t *t, const uint8_t *args,
                                   uint8_t args_len)
{
    if ((t == NULL) || (args == NULL) || (args_len != OBSW_THRUSTER_START_ARGS_LEN)) {
        return FAIL_ILLEGAL_APP_DATA;
    }
    float duration = be_f32(&args[0]);
    /* !(x > 0) also refuses NaN */
    if (!(duration > 0.0f) || (isinf(duration) != 0)) {
        return FAIL_ILLEGAL_APP_DATA;
    }
    for (uint8_t i = 0U; i < 3U; i++) {
        float f = be_f32(&args[4U + (4U * i)]);
        /* fabsf(NaN) <= x is false, so NaN and infinity are refused */
        if (!(fabsf(f) <= t->max_force)) {
            return FAIL_ILLEGAL_APP_DATA;
        }
    }
    if (!allowed_now(t)) {
        return FAIL_MODE_GATED;
    }
    return 0U;
}

int obsw_thruster_start(obsw_thruster_ctx_t *t, const uint8_t *args, uint8_t args_len)
{
    if (obsw_thruster_check_start(t, args, args_len) != 0U) {
        return -1;
    }
    t->remaining_s = be_f32(&args[0]);
    for (uint8_t i = 0U; i < 3U; i++) {
        t->force[i] = be_f32(&args[4U + (4U * i)]);
    }
    t->active = true;
    return 0;
}

void obsw_thruster_stop(obsw_thruster_ctx_t *t)
{
    if (t == NULL) {
        return;
    }
    t->active      = false;
    t->remaining_s = 0.0f;
    t->force[0]    = 0.0f;
    t->force[1]    = 0.0f;
    t->force[2]    = 0.0f;
}

void obsw_thruster_step(obsw_thruster_ctx_t *t, float dt, float out[3])
{
    if (out == NULL) {
        return;
    }
    out[0] = 0.0f;
    out[1] = 0.0f;
    out[2] = 0.0f;
    if ((t == NULL) || !t->active) {
        return;
    }
    if (!allowed_now(t) || !(dt > 0.0f)) {
        obsw_thruster_stop(t);
        return;
    }
    float share = (t->remaining_s < dt) ? (t->remaining_s / dt) : 1.0f;
    out[0]      = t->force[0] * share;
    out[1]      = t->force[1] * share;
    out[2]      = t->force[2] * share;
    t->remaining_s -= dt;
    if (t->remaining_s <= REMAINING_EPS_S) {
        obsw_thruster_stop(t);
    }
}

uint16_t obsw_thruster_s8_check_start(const uint8_t *args, uint8_t args_len, void *ctx)
{
    return obsw_thruster_check_start((const obsw_thruster_ctx_t *)ctx, args, args_len);
}

int obsw_thruster_s8_start(const uint8_t *args, uint8_t args_len, void *ctx)
{
    return obsw_thruster_start((obsw_thruster_ctx_t *)ctx, args, args_len);
}

uint16_t obsw_thruster_s8_check_stop(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)args;
    (void)ctx;
    return (args_len == 0U) ? 0U : FAIL_ILLEGAL_APP_DATA;
}

int obsw_thruster_s8_stop(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)args;
    (void)args_len;
    obsw_thruster_stop((obsw_thruster_ctx_t *)ctx);
    return 0;
}
