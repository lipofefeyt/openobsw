/**
 * @file pointing.h
 * @brief NOMINAL-mode pointing target: nadir, or a commanded inertial attitude.
 *
 * The target quaternion handed to obsw_adcs_set_target() each control step
 * comes from obsw_pointing_target():
 *   - NADIR (default): body -z towards the Earth on a circular orbit, from
 *     the time since epoch, altitude and inclination (obsw_pointing_nadir()).
 *   - INERTIAL: a body-to-ECI quaternion commanded from the ground with
 *     TC(8,1) function OBSW_S8_FN_SET_POINTING (#175), held until changed.
 *
 * S8 argument layout (big-endian, after function_id and args_len):
 *   NADIR:    mode (uint8 = 0)                                   1 byte
 *   INERTIAL: mode (uint8 = 1) | q_w | q_x | q_y | q_z (float32) 17 bytes
 * An INERTIAL quaternion must be unit length within OBSW_POINTING_NORM_TOL;
 * it is not normalised on board, so a corrupted value is refused, not used.
 *
 * Leaving SAFE must not reuse an old target: call obsw_pointing_reset()
 * on SAFE entry, which returns to NADIR.
 */
#ifndef OBSW_AOCS_POINTING_H
#define OBSW_AOCS_POINTING_H

#include "obsw/aocs/adcs.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBSW_POINTING_NADIR    0U /**< SRDB aocs_pointing_mode NADIR    */
#define OBSW_POINTING_INERTIAL 1U /**< SRDB aocs_pointing_mode INERTIAL */

#define OBSW_POINTING_ARGS_NADIR_LEN    1U
#define OBSW_POINTING_ARGS_INERTIAL_LEN 17U

/** Largest accepted | |q| - 1 | for a commanded quaternion */
#define OBSW_POINTING_NORM_TOL 1.0e-3f

typedef struct {
    uint8_t mode;           /**< OBSW_POINTING_NADIR or _INERTIAL         */
    obsw_quat_t q_inertial; /**< Commanded target, used in INERTIAL only  */
} obsw_pointing_ctx_t;

/** NADIR, with the identity as the (unused) inertial target. */
void obsw_pointing_init(obsw_pointing_ctx_t *p);

/** Back to NADIR; call on SAFE entry. Same as obsw_pointing_init(). */
void obsw_pointing_reset(obsw_pointing_ctx_t *p);

/** True if args is a valid NADIR or INERTIAL command (layout above). */
bool obsw_pointing_args_valid(const uint8_t *args, uint8_t args_len);

/**
 * Apply a command. @return 0, or -1 (state unchanged) if p is NULL or the
 * arguments are not valid.
 */
int obsw_pointing_command(obsw_pointing_ctx_t *p, const uint8_t *args, uint8_t args_len);

/**
 * Nadir-pointing body-to-ECI quaternion on a circular orbit.
 * Frame: body +z = zenith, body -z = nadir, body +x = along-track,
 * body +y = orbit normal.
 */
void obsw_pointing_nadir(float t_s, float alt_km, float inc_deg, obsw_quat_t *q_out);

/** The current target: obsw_pointing_nadir() in NADIR, the command in INERTIAL. */
void obsw_pointing_target(const obsw_pointing_ctx_t *p, float t_s, float alt_km, float inc_deg,
                          obsw_quat_t *q_out);

/* S8 glue: obsw_s8_check_fn_t and obsw_s8_fn_t for OBSW_S8_FN_SET_POINTING,
 * with an obsw_pointing_ctx_t as ctx. The check returns 0 or 0x0005. */
uint16_t obsw_pointing_s8_check(const uint8_t *args, uint8_t args_len, void *ctx);
int obsw_pointing_s8_set(const uint8_t *args, uint8_t args_len, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* OBSW_AOCS_POINTING_H */
