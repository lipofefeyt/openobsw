/**
 * @file thruster.h
 * @brief Commanded thruster burns: a body-frame force held for a duration.
 *
 * TC(8,1) function OBSW_S8_FN_START_BURN starts a burn, OBSW_S8_FN_STOP_BURN
 * ends it (#180). Each control step, obsw_thruster_step() gives the force to
 * output for that step; the host sim sends it in the actuator frame.
 *
 * Start arguments (big-endian, after function_id and args_len), 16 bytes:
 *   duration [s] | f_x | f_y | f_z [N]        (all float32)
 * Refused unless every value is finite, the duration is positive, each force
 * component is within +/- max_force, and the platform allows burns (the
 * reference builds: NOMINAL only). Stop takes no arguments and is always
 * accepted. A new start replaces a burn in progress.
 *
 * A burn also ends when the platform stops allowing burns (for example on
 * entering SAFE): the next step outputs zero.
 */
#ifndef OBSW_AOCS_THRUSTER_H
#define OBSW_AOCS_THRUSTER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBSW_THRUSTER_START_ARGS_LEN 16U

/** Returns true while burns are allowed (e.g. mode is NOMINAL). */
typedef bool (*obsw_thruster_allowed_fn_t)(void *ctx);

typedef struct {
    float max_force;   /**< Per-axis limit [N]; the platform may update it */
    float force[3];    /**< Commanded force of the burn in progress [N]    */
    float remaining_s; /**< Burn time left [s]                             */
    bool active;
    obsw_thruster_allowed_fn_t allowed; /**< NULL = always allowed */
    void *allowed_ctx;
} obsw_thruster_ctx_t;

/** Idle, with the given per-axis force limit and burn permission. */
void obsw_thruster_init(obsw_thruster_ctx_t *t, float max_force, obsw_thruster_allowed_fn_t allowed,
                        void *allowed_ctx);

/**
 * Check start arguments. @return 0 if valid, else the TM(1,2) failure code:
 * 0x0005 for bad arguments, 0x0007 if burns are not allowed now.
 */
uint16_t obsw_thruster_check_start(const obsw_thruster_ctx_t *t, const uint8_t *args,
                                   uint8_t args_len);

/** Start a burn. @return 0, or -1 (state unchanged) if the check fails. */
int obsw_thruster_start(obsw_thruster_ctx_t *t, const uint8_t *args, uint8_t args_len);

/** End any burn; the next step outputs zero. */
void obsw_thruster_stop(obsw_thruster_ctx_t *t);

/**
 * Advance by dt seconds and write the force for this step to out[3]: the
 * commanded force while the burn lasts, scaled down on its last, partial
 * step so the impulse is force x duration; zero when idle or not allowed.
 */
void obsw_thruster_step(obsw_thruster_ctx_t *t, float dt, float out[3]);

/* S8 glue, with an obsw_thruster_ctx_t as ctx */
uint16_t obsw_thruster_s8_check_start(const uint8_t *args, uint8_t args_len, void *ctx);
int obsw_thruster_s8_start(const uint8_t *args, uint8_t args_len, void *ctx);
uint16_t obsw_thruster_s8_check_stop(const uint8_t *args, uint8_t args_len, void *ctx);
int obsw_thruster_s8_stop(const uint8_t *args, uint8_t args_len, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* OBSW_AOCS_THRUSTER_H */
