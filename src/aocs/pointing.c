/**
 * @file pointing.c
 * @brief NOMINAL-mode pointing target: nadir, or a commanded inertial attitude.
 */
#include "obsw/aocs/pointing.h"
#include "obsw/util/bytes.h"

#include <math.h>
#include <stddef.h>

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

static obsw_quat_t args_quat(const uint8_t *args)
{
    obsw_quat_t q;
    q.w = be_f32(&args[1]);
    q.x = be_f32(&args[5]);
    q.y = be_f32(&args[9]);
    q.z = be_f32(&args[13]);
    return q;
}

void obsw_pointing_init(obsw_pointing_ctx_t *p)
{
    if (p == NULL) {
        return;
    }
    p->mode       = OBSW_POINTING_NADIR;
    p->q_inertial = (obsw_quat_t){1.0f, 0.0f, 0.0f, 0.0f};
}

void obsw_pointing_reset(obsw_pointing_ctx_t *p)
{
    obsw_pointing_init(p);
}

bool obsw_pointing_args_valid(const uint8_t *args, uint8_t args_len)
{
    if (args == NULL) {
        return false;
    }
    if ((args[0] == OBSW_POINTING_NADIR) && (args_len == OBSW_POINTING_ARGS_NADIR_LEN)) {
        return true;
    }
    if ((args[0] != OBSW_POINTING_INERTIAL) || (args_len != OBSW_POINTING_ARGS_INERTIAL_LEN)) {
        return false;
    }
    obsw_quat_t q = args_quat(args);
    float norm2   = (q.w * q.w) + (q.x * q.x) + (q.y * q.y) + (q.z * q.z);
    /* NaN fails both comparisons and is refused */
    float norm = sqrtf(norm2);
    return (norm >= (1.0f - OBSW_POINTING_NORM_TOL)) && (norm <= (1.0f + OBSW_POINTING_NORM_TOL));
}

int obsw_pointing_command(obsw_pointing_ctx_t *p, const uint8_t *args, uint8_t args_len)
{
    if ((p == NULL) || !obsw_pointing_args_valid(args, args_len)) {
        return -1;
    }
    if (args[0] == OBSW_POINTING_NADIR) {
        p->mode = OBSW_POINTING_NADIR;
    } else {
        p->q_inertial = args_quat(args);
        p->mode       = OBSW_POINTING_INERTIAL;
    }
    return 0;
}

void obsw_pointing_nadir(float t_s, float alt_km, float inc_deg, obsw_quat_t *q_out)
{
    static const float MU_EARTH = 3.986004418e14f; /* m^3/s^2 */
    static const float R_EARTH  = 6.371e6f;        /* m       */
    static const float DEG2RAD  = 3.14159265f / 180.0f;

    if (q_out == NULL) {
        return;
    }

    float r_orbit   = R_EARTH + (alt_km * 1.0e3f);
    float omega_orb = sqrtf(MU_EARTH / (r_orbit * r_orbit * r_orbit));
    float nu        = omega_orb * t_s;
    float inc       = inc_deg * DEG2RAD;

    /* Unit radial r and unit velocity v for a circular orbit in ECI */
    float r[3] = {cosf(nu), sinf(nu) * cosf(inc), sinf(nu) * sinf(inc)};
    float v[3] = {-sinf(nu), cosf(nu) * cosf(inc), cosf(nu) * sinf(inc)};

    /* Orbit normal h = r x v (body +y in ECI) */
    float h[3] = {(r[1] * v[2]) - (r[2] * v[1]), (r[2] * v[0]) - (r[0] * v[2]),
                  (r[0] * v[1]) - (r[1] * v[0])};
    float hn   = sqrtf((h[0] * h[0]) + (h[1] * h[1]) + (h[2] * h[2]));
    if (hn > 1e-10f) {
        h[0] /= hn;
        h[1] /= hn;
        h[2] /= hn;
    }

    /* R (body to ECI): columns are body +x = v, +y = h, +z = r in ECI */
    float R[3][3] = {
        {v[0], h[0], r[0]},
        {v[1], h[1], r[1]},
        {v[2], h[2], r[2]},
    };

    /* Shepperd's method: R to unit quaternion [w, x, y, z] */
    float tr = R[0][0] + R[1][1] + R[2][2];
    float s;
    if (tr > 0.0f) {
        s        = 0.5f / sqrtf(tr + 1.0f);
        q_out->w = 0.25f / s;
        q_out->x = (R[2][1] - R[1][2]) * s;
        q_out->y = (R[0][2] - R[2][0]) * s;
        q_out->z = (R[1][0] - R[0][1]) * s;
    } else if ((R[0][0] > R[1][1]) && (R[0][0] > R[2][2])) {
        s        = 2.0f * sqrtf(1.0f + R[0][0] - R[1][1] - R[2][2]);
        q_out->w = (R[2][1] - R[1][2]) / s;
        q_out->x = 0.25f * s;
        q_out->y = (R[0][1] + R[1][0]) / s;
        q_out->z = (R[0][2] + R[2][0]) / s;
    } else if (R[1][1] > R[2][2]) {
        s        = 2.0f * sqrtf(1.0f + R[1][1] - R[0][0] - R[2][2]);
        q_out->w = (R[0][2] - R[2][0]) / s;
        q_out->x = (R[0][1] + R[1][0]) / s;
        q_out->y = 0.25f * s;
        q_out->z = (R[2][1] + R[1][2]) / s;
    } else {
        s        = 2.0f * sqrtf(1.0f + R[2][2] - R[0][0] - R[1][1]);
        q_out->w = (R[1][0] - R[0][1]) / s;
        q_out->x = (R[0][2] + R[2][0]) / s;
        q_out->y = (R[2][1] + R[1][2]) / s;
        q_out->z = 0.25f * s;
    }
    (void)obsw_quat_normalise(q_out);
}

void obsw_pointing_target(const obsw_pointing_ctx_t *p, float t_s, float alt_km, float inc_deg,
                          obsw_quat_t *q_out)
{
    if ((p == NULL) || (q_out == NULL)) {
        return;
    }
    if (p->mode == OBSW_POINTING_INERTIAL) {
        *q_out = p->q_inertial;
    } else {
        obsw_pointing_nadir(t_s, alt_km, inc_deg, q_out);
    }
}

uint16_t obsw_pointing_s8_check(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)ctx;
    return obsw_pointing_args_valid(args, args_len) ? 0U : 0x0005U; /* ILLEGAL_APP_DATA */
}

int obsw_pointing_s8_set(const uint8_t *args, uint8_t args_len, void *ctx)
{
    return obsw_pointing_command((obsw_pointing_ctx_t *)ctx, args, args_len);
}
