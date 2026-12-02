/**
 * @file src/platform/zynqmp/main.c
 * @brief ZynqMP PS bare-metal entry point.
 *
 * Runs the openobsw PUS stack on ZynqMP Cortex-A53 (APU).
 * Uses Cadence UART HAL for I/O (uart0 @ 0xFF000000).
 * Wire protocol v4: type-prefixed frames (same as obsw_sim).
 */

#include "obsw/hal/io.h"
#include "obsw/obsw.h"
#include "obsw/aocs/bdot.h"
#include "obsw/aocs/adcs.h"
#include "obsw/pus/s8.h"
#include "obsw/srdb_generated.h"
#include "obsw/fdir/fsm.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

extern obsw_io_ops_t obsw_uart_ops;
extern void obsw_uart_init(void);

#define OBSW_FRAME_TC       0x01U
#define OBSW_FRAME_SENSOR   0x02U
#define OBSW_FRAME_ACTUATOR 0x03U
#define OBSW_FRAME_TM       0x04U
#define OBSW_SYNC_BYTE      0xFFU

/* obsw_sensor_frame_t of wire protocol v4 (sim/sensor_inject.h), 50 B. A frame
 * of any other length is ignored: no actuator frame, end-of-tick only. The
 * thermal fields at the end are not used on this target. */
#define OBSW_SENSOR_FRAME_LEN 50U

/* ------------------------------------------------------------------ */
/* UART helpers                                                        */
/* ------------------------------------------------------------------ */

static void uart_putc(uint8_t c)
{
    obsw_uart_ops.write(&c, 1, obsw_uart_ops.ctx);
}

static void uart_getc_blocking(uint8_t *c)
{
    while (obsw_uart_ops.read(c, 1, obsw_uart_ops.ctx) == 0)
        ;
}

static void uart_write_u16_be(uint16_t v)
{
    uart_putc((uint8_t)(v >> 8));
    uart_putc((uint8_t)(v & 0xFF));
}

static void write_frame(uint8_t type, const uint8_t *data, uint16_t len)
{
    uart_putc(type);
    uart_write_u16_be(len);
    obsw_uart_ops.write(data, len, obsw_uart_ops.ctx);
}

static void write_sync(void)
{
    uart_putc(OBSW_SYNC_BYTE);
}

/* ------------------------------------------------------------------ */
/* Fatal exception report (called from the vectors in startup.S)       */
/* ------------------------------------------------------------------ */

void zynqmp_exception(uint64_t vector, uint64_t esr, uint64_t elr, uint64_t far);

static void uart_write_str(const char *s)
{
    obsw_uart_ops.write((const uint8_t *)s, (uint16_t)strlen(s), obsw_uart_ops.ctx);
}

static void uart_write_hex(uint64_t v, unsigned digits)
{
    static const char hex[] = "0123456789abcdef";
    char buf[18];
    unsigned n = 0;

    buf[n++] = '0';
    buf[n++] = 'x';
    while (digits-- > 0U)
        buf[n++] = hex[(v >> (4U * digits)) & 0xFU];
    obsw_uart_ops.write((const uint8_t *)buf, (uint16_t)n, obsw_uart_ops.ctx);
}

/**
 * Report an exception as one text line, then return to the halt loop in
 * startup.S. Every exception is fatal on this target. vector is the
 * table entry (0 to 15: groups of four for current EL with SP0, current
 * EL with SPx, lower EL AArch64, lower EL AArch32; sync, IRQ, FIQ, SError).
 */
void zynqmp_exception(uint64_t vector, uint64_t esr, uint64_t elr, uint64_t far)
{
    uart_write_str("\r\n[OBSW] FATAL: exception vector ");
    uart_write_hex(vector, 1U);
    uart_write_str(" ESR=");
    uart_write_hex(esr, 8U);
    uart_write_str(" ELR=");
    uart_write_hex(elr, 16U);
    uart_write_str(" FAR=");
    uart_write_hex(far, 16U);
    uart_write_str("\r\n");
}

static uint8_t read_frame(uint8_t *buf, uint16_t bufsize, uint16_t *out_len)
{
    uint8_t type, hi, lo;
    uart_getc_blocking(&type);
    uart_getc_blocking(&hi);
    uart_getc_blocking(&lo);

    uint16_t len = (uint16_t)(((uint16_t)hi << 8) | lo);
    if (len > bufsize) {
        /* Too long to keep: read it to its end anyway, so its bytes are not
         * parsed as new frames. Type 0 means "no action"; the frame is still
         * answered with 0xFF (#152). */
        uint8_t discard;
        for (uint16_t i = 0; i < len; i++)
            uart_getc_blocking(&discard);
        *out_len = 0;
        return 0;
    }

    for (uint16_t i = 0; i < len; i++)
        uart_getc_blocking(&buf[i]);

    *out_len = len;
    return type;
}

/* ------------------------------------------------------------------ */
/* Nadir-pointing target (mirrors compute_nadir_quat in sim/main.c)   */
/* ------------------------------------------------------------------ */

/* Orbit defaults — match SRDB parameters.yaml defaults.
 * Override via TC(20,1) on a target with full S20 context. */
#define ZYNQMP_ALT_KM   550.0f
#define ZYNQMP_INC_DEG   97.4f

static void compute_nadir_quat(float t_s, float alt_km, float inc_deg,
                                obsw_quat_t *q_out)
{
    static const float MU_EARTH = 3.986004418e14f;
    static const float R_EARTH  = 6.371e6f;
    static const float DEG2RAD  = 3.14159265f / 180.0f;

    float r_orbit   = R_EARTH + alt_km * 1.0e3f;
    float omega_orb = sqrtf(MU_EARTH / (r_orbit * r_orbit * r_orbit));
    float nu        = omega_orb * t_s;
    float inc       = inc_deg * DEG2RAD;

    float r[3] = { cosf(nu), sinf(nu) * cosf(inc), sinf(nu) * sinf(inc) };
    float v[3] = { -sinf(nu), cosf(nu) * cosf(inc), cosf(nu) * sinf(inc) };

    float h[3] = { r[1]*v[2] - r[2]*v[1],
                   r[2]*v[0] - r[0]*v[2],
                   r[0]*v[1] - r[1]*v[0] };
    float hn = sqrtf(h[0]*h[0] + h[1]*h[1] + h[2]*h[2]);
    if (hn > 1e-10f) { h[0] /= hn; h[1] /= hn; h[2] /= hn; }

    float R[3][3] = {
        { v[0], h[0], r[0] },
        { v[1], h[1], r[1] },
        { v[2], h[2], r[2] },
    };

    float tr = R[0][0] + R[1][1] + R[2][2];
    float s;
    if (tr > 0.0f) {
        s = 0.5f / sqrtf(tr + 1.0f);
        q_out->w = 0.25f / s;
        q_out->x = (R[2][1] - R[1][2]) * s;
        q_out->y = (R[0][2] - R[2][0]) * s;
        q_out->z = (R[1][0] - R[0][1]) * s;
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        s = 2.0f * sqrtf(1.0f + R[0][0] - R[1][1] - R[2][2]);
        q_out->w = (R[2][1] - R[1][2]) / s;
        q_out->x = 0.25f * s;
        q_out->y = (R[0][1] + R[1][0]) / s;
        q_out->z = (R[0][2] + R[2][0]) / s;
    } else if (R[1][1] > R[2][2]) {
        s = 2.0f * sqrtf(1.0f + R[1][1] - R[0][0] - R[2][2]);
        q_out->w = (R[0][2] - R[2][0]) / s;
        q_out->x = (R[0][1] + R[1][0]) / s;
        q_out->y = 0.25f * s;
        q_out->z = (R[2][1] + R[1][2]) / s;
    } else {
        s = 2.0f * sqrtf(1.0f + R[2][2] - R[0][0] - R[1][1]);
        q_out->w = (R[1][0] - R[0][1]) / s;
        q_out->x = (R[0][2] + R[2][0]) / s;
        q_out->y = (R[2][1] + R[1][2]) / s;
        q_out->z = 0.25f * s;
    }
    obsw_quat_normalise(q_out);
}

/* ------------------------------------------------------------------ */
/* S8 FSM callbacks                                                    */
/* ------------------------------------------------------------------ */

static int fn_recover_nominal(const uint8_t *a, uint8_t l, void *ctx)
{ (void)a; (void)l; obsw_fsm_to_nominal((obsw_fsm_ctx_t *)ctx); return 0; }
static int fn_request_safe(const uint8_t *a, uint8_t l, void *ctx)
{ (void)a; (void)l; obsw_fsm_to_safe((obsw_fsm_ctx_t *)ctx); return 0; }
static int fn_request_standby(const uint8_t *a, uint8_t l, void *ctx)
{ (void)a; (void)l; obsw_fsm_to_standby((obsw_fsm_ctx_t *)ctx); return 0; }

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

int main(void)
{
    obsw_uart_init();

    const char *banner = "[OBSW] ZynqMP started (wire protocol v4).\r\n";
    obsw_uart_ops.write((const uint8_t *)banner,
                        (uint16_t)strlen(banner), obsw_uart_ops.ctx);

    const char *version = "[OBSW] openobsw v" OBSW_VERSION_STRING "\r\n"
                          "[OBSW] SRDB version: " SRDB_VERSION "\r\n";
    obsw_uart_ops.write((const uint8_t *)version,
                        (uint16_t)strlen(version), obsw_uart_ops.ctx);

    /* TM store */
    obsw_tm_store_t tm_store;
    obsw_tm_store_init(&tm_store);

    /* FSM */
    static const obsw_fsm_tc_entry_t safe_whitelist[] = SRDB_SAFE_TC_WHITELIST;
    obsw_fsm_ctx_t fsm_ctx = {0};
    obsw_fsm_config_t fsm_cfg = {
        .on_enter_safe     = NULL,
        .on_exit_safe      = NULL,
        .hook_ctx          = NULL,
        .safe_tc_whitelist = safe_whitelist,
        .whitelist_len     = SRDB_SAFE_TC_COUNT,
    };
    obsw_fsm_init(&fsm_ctx, &fsm_cfg);

    /* AOCS */
    obsw_bdot_ctx_t bdot_ctx;
    obsw_bdot_config_t bdot_cfg = { .gain = 1.0e4f, .max_dipole = 10.0f };
    obsw_bdot_init(&bdot_ctx, &bdot_cfg);

    obsw_adcs_ctx_t adcs_ctx;
    obsw_adcs_config_t adcs_cfg = {
        .kp = 0.5f, .kd = 0.1f, .max_torque = 0.01f
    };
    obsw_adcs_init(&adcs_ctx, &adcs_cfg);

    /* PUS contexts */
    obsw_s1_ctx_t s1_ctx = {0};
    s1_ctx.tm_store = &tm_store;
    s1_ctx.apid     = SRDB_APID_DEFAULT;

    obsw_s17_ctx_t s17_ctx = {0};
    s17_ctx.tm_store = &tm_store;
    s17_ctx.s1       = &s1_ctx;
    s17_ctx.apid     = SRDB_APID_DEFAULT;

    obsw_s8_entry_t s8_table[] = {
        {.function_id = OBSW_S8_FN_RECOVER_NOMINAL, .fn = fn_recover_nominal, .ctx = &fsm_ctx},
        {.function_id = OBSW_S8_FN_REQUEST_SAFE,    .fn = fn_request_safe,    .ctx = &fsm_ctx},
        {.function_id = OBSW_S8_FN_REQUEST_STANDBY, .fn = fn_request_standby, .ctx = &fsm_ctx},
    };
    obsw_s8_ctx_t s8_ctx = {0};
    s8_ctx.tm_store  = &tm_store;
    s8_ctx.s1        = &s1_ctx;
    s8_ctx.apid      = SRDB_APID_DEFAULT;
    s8_ctx.table     = s8_table;
    s8_ctx.table_len = 3;

    /* Dispatcher */
    obsw_tc_route_t routes[] = {
        { .apid = 0xFFFF, .service = 17, .subservice = 1,
          .handler = obsw_s17_ping, .ctx = &s17_ctx },
        { .apid = 0xFFFF, .service = 8,  .subservice = 1,
          .handler = obsw_s8_perform, .ctx = &s8_ctx },
    };
    obsw_tc_dispatcher_t dispatcher;
    obsw_tc_dispatcher_init(&dispatcher, routes,
                            sizeof(routes) / sizeof(routes[0]),
                            obsw_s1_dispatch_responder, &s1_ctx);
    obsw_tc_dispatcher_set_gate(&dispatcher, obsw_fsm_tc_gate, &fsm_ctx);

    float last_sim_time = 0.0f;
    uint8_t frame[256];
    uint16_t frame_len;

    while (1) {
        uint8_t type = read_frame(frame, sizeof(frame), &frame_len);

        if (type == OBSW_FRAME_TC) {
            obsw_tc_dispatcher_feed(&dispatcher, frame, frame_len);

        } else if (type == OBSW_FRAME_SENSOR && frame_len == OBSW_SENSOR_FRAME_LEN) {
            float mag_x, mag_y, mag_z;
            uint8_t mag_valid;
            float st_qw, st_qx, st_qy, st_qz;
            uint8_t st_valid;
            float gx, gy, gz;
            uint8_t gyro_valid;
            float sim_time;

            uint8_t *p = frame;
            memcpy(&mag_x,    p, 4); p += 4;
            memcpy(&mag_y,    p, 4); p += 4;
            memcpy(&mag_z,    p, 4); p += 4;
            mag_valid = *p++;
            memcpy(&st_qw,   p, 4); p += 4;
            memcpy(&st_qx,   p, 4); p += 4;
            memcpy(&st_qy,   p, 4); p += 4;
            memcpy(&st_qz,   p, 4); p += 4;
            st_valid = *p++;
            memcpy(&gx,      p, 4); p += 4;
            memcpy(&gy,      p, 4); p += 4;
            memcpy(&gz,      p, 4); p += 4;
            gyro_valid = *p++;
            memcpy(&sim_time, p, 4);

            float dt = sim_time - last_sim_time;
            if (dt <= 0.0f) dt = 0.1f;
            last_sim_time = sim_time;

            float act[8] = {0};
            act[7] = sim_time;

            obsw_fsm_mode_t cur_mode = obsw_fsm_mode(&fsm_ctx);
            if (cur_mode == OBSW_FSM_NOMINAL && st_valid && gyro_valid) {
                obsw_quat_t q_nadir;
                compute_nadir_quat(sim_time, ZYNQMP_ALT_KM, ZYNQMP_INC_DEG, &q_nadir);
                obsw_adcs_set_target(&adcs_ctx, &q_nadir);

                obsw_quat_t q = { st_qw, st_qx, st_qy, st_qz };
                float omega[3] = { gx, gy, gz };
                obsw_adcs_output_t out;
                if (obsw_adcs_step(&adcs_ctx, &q, omega, &out)) {
                    act[3] = out.torque_cmd[0];
                    act[4] = out.torque_cmd[1];
                    act[5] = out.torque_cmd[2];
                    act[6] = 1.0f;
                }
            } else if (cur_mode == OBSW_FSM_SAFE && mag_valid) {
                float b[3] = { mag_x, mag_y, mag_z };
                obsw_bdot_output_t out;
                obsw_bdot_step(&bdot_ctx, b, dt, &out);
                act[0] = out.m_cmd[0];
                act[1] = out.m_cmd[1];
                act[2] = out.m_cmd[2];
                act[6] = 0.0f;
            }

            uint8_t act_buf[29];
            uint8_t *q = act_buf;
            for (int i = 0; i < 6; i++) {
                memcpy(q, &act[i], 4); q += 4;
            }
            *q++ = (uint8_t)act[6];
            memcpy(q, &act[7], 4);
            write_frame(OBSW_FRAME_ACTUATOR, act_buf, 29);
        }

        /* Room for any packet the store holds: a smaller buffer would leave
         * a longer packet at the head of the store, blocking all later TM. */
        static uint8_t pkt[OBSW_TM_MAX_PACKET_LEN];
        uint16_t plen = 0;
        while (obsw_tm_store_dequeue(&tm_store, pkt,
                                     sizeof(pkt), &plen) == OBSW_TM_OK) {
            write_frame(OBSW_FRAME_TM, pkt, plen);
        }
        write_sync();
    }
}
