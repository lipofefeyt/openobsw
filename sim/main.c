/**
 * @file sim/main.c
 * @brief Host simulation harness — wire protocol v5 (sensor_inject.h).
 *
 * Type 0x01: TC uplink   [0x01][uint16 BE len][TC bytes]
 * Type 0x02: Sensor data [0x02][uint16 BE len][obsw_sensor_frame_t, 50 B]
 */

#include "obsw/obsw.h"
#include "obsw/aocs/bdot.h"
#include "obsw/aocs/adcs.h"
#include "obsw/aocs/pointing.h"
#include "obsw/aocs/thruster.h"
#include "obsw/srdb_generated.h"
#include "sensor_inject.h"
#include "obsw/pus/s20.h"
#include "obsw/pus/s9.h"

#ifdef OBSW_ENABLE_ORBITFABRIC_CONTRACT
#include "orbitfabric_contract_adapter.h"
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* stdout helpers                                                       */
/* ------------------------------------------------------------------ */

static void write_tm_packet(const uint8_t *pkt, uint16_t len)
{
    uint8_t hdr[3] = {
        OBSW_FRAME_TM,
        (uint8_t)(len >> 8),
        (uint8_t)(len & 0xFFU)
    };
    fwrite(hdr, 1, 3, stdout);
    fwrite(pkt, 1, len, stdout);
    fflush(stdout);
}

static void write_sync_byte(void)
{
    uint8_t sync = 0xFFU;
    fwrite(&sync, 1, 1, stdout);
    fflush(stdout);
}


static void write_actuator_frame(const obsw_actuator_frame_t *act)
{
    uint16_t len = OBSW_ACTUATOR_FRAME_LEN;
    uint8_t  hdr[3] = {
        OBSW_FRAME_ACTUATOR,
        (uint8_t)(len >> 8),
        (uint8_t)(len & 0xFFU)
    };
    fwrite(hdr, 1, 3, stdout);
    fwrite(act, 1, len, stdout);
    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/* TM drain                                                            */
/* ------------------------------------------------------------------ */

static obsw_tm_store_t tm_store;

/* ------------------------------------------------------------------ */
/* Service contexts                                                    */
/* ------------------------------------------------------------------ */

static obsw_s1_ctx_t  s1_ctx  = {0};
static obsw_s3_ctx_t  s3_ctx  = {0};
static obsw_s5_ctx_t  s5_ctx  = {0};
static obsw_s8_ctx_t  s8_ctx  = {0};
static obsw_s17_ctx_t s17_ctx = {0};
static obsw_obt_t     obt     = {0};
static obsw_s9_ctx_t  s9_ctx  = {.obt = &obt};
static obsw_s20_ctx_t  s20_ctx = {0};
static obsw_s12_ctx_t  s12_ctx = {0};
static obsw_s12_def_t  s12_defs[16];

/* The SRDB's limit events are raised by S12, whose auxiliary data is always
 * one float32: fail the build if events.yaml declares anything else. */
_Static_assert(SRDB_EVENT_POWER_FAULT_3V3_AUX_LEN == OBSW_S12_EVENT_AUX_LEN, "power_fault_3v3 aux");
_Static_assert(SRDB_EVENT_POWER_FAULT_5V_AUX_LEN == OBSW_S12_EVENT_AUX_LEN, "power_fault_5v aux");
_Static_assert(SRDB_EVENT_TEMPERATURE_SOFT_LIMIT_AUX_LEN == OBSW_S12_EVENT_AUX_LEN,
               "temperature_soft_limit aux");
_Static_assert(SRDB_EVENT_TEMPERATURE_HARD_LIMIT_AUX_LEN == OBSW_S12_EVENT_AUX_LEN,
               "temperature_hard_limit aux");
static obsw_s19_ctx_t  s19_ctx = {0};
static obsw_s19_def_t  s19_defs[8];
static obsw_s11_ctx_t  s11_ctx = {0};
static obsw_s11_activity_t s11_acts[8];
static obsw_s6_ctx_t  s6_ctx  = {0};
static obsw_fsm_ctx_t fsm_ctx = {0};
static obsw_pointing_ctx_t pointing; /* NOMINAL target: nadir or commanded (#175) */
static obsw_thruster_ctx_t thruster; /* commanded burns (#180) */

/* Burns run in NOMINAL only: refused otherwise, and ended on leaving it */
static bool thruster_allowed(void *ctx)
{
    return obsw_fsm_mode((const obsw_fsm_ctx_t *)ctx) == OBSW_FSM_NOMINAL;
}

/* S6 patch RAM: 4 KB at ground address 0, matching opensvf ObcEquipment's
 * S6_SIMULATED_MEMORY_SIZE so the same S6 campaign runs against both. */
static uint8_t s6_patch_ram[4096];
static const obsw_s6_region_t s6_regions[] = {
    {.start = 0x00000000U, .size = sizeof(s6_patch_ram), .base = s6_patch_ram,
     .access = OBSW_S6_ACCESS_READ | OBSW_S6_ACCESS_WRITE},
};
static obsw_wd_ctx_t  wd_ctx  = {0};

static uint16_t param_safe_entry_count = 0;
static uint32_t param_wd_kick_count    = 0;

/* Boot-time HK sets. Pointers only, in SRDB parameter order: widths come
 * from SRDB_HK_<SET>_SIZES at init (obsw_s3_bind_sizes), so TM(3,25)
 * always matches the generated XTCE. Each variable has its SRDB width. */
#define HK_PARAMS(name, ...)                                                   \
    static obsw_s3_param_t name[] = {__VA_ARGS__}

/* nominal_hk (SID 1): thermal and power are S20 stubs in the sim */
static int16_t  hk_obc_temperature = 0;  /* raw; degC = 0.1 * raw - 40   */
static uint16_t hk_obc_v3v3        = 0;  /* obc_voltage_3v3 [mV]        */
static uint16_t hk_obc_v5v         = 0;  /* obc_voltage_5v [mV]         */
static uint32_t hk_obc_uptime      = 0;  /* obc_uptime [s]              */
HK_PARAMS(nominal_hk_params,
          {.ptr = &hk_obc_temperature}, {.ptr = &hk_obc_v3v3},
          {.ptr = &hk_obc_v5v}, {.ptr = &hk_obc_uptime});

/* fdir_hk (SID 2) */
static uint32_t hk_wd_ticks_remaining = 0;
HK_PARAMS(fdir_hk_params,
          {.ptr = &param_safe_entry_count}, {.ptr = &param_wd_kick_count},
          {.ptr = &hk_wd_ticks_remaining});

/* DHS OBC HK — reported in TM(3,25) set_id=3, consumed by opensvf */
static uint8_t  param_obc_mode        = 0;   /* SRDB_ENUM_OBC_MODE_*         */
static uint32_t param_obc_obt         = 0;   /* on-board time [s]            */
static uint8_t  param_obc_wd_status   = 0;   /* SRDB_ENUM_OBC_WATCHDOG_STATUS_* */
static uint8_t  param_obc_mem_pct     = 0;   /* mass-memory fill % (stub)    */
static uint8_t  param_obc_health      = 0;   /* SRDB_ENUM_OBC_HEALTH_* (stub) */
static uint16_t param_obc_reset_count = 0;   /* reset counter (stub = 0)     */
static uint8_t  param_obc_cpu_load    = 0;   /* CPU utilisation % (stub)     */
HK_PARAMS(dhs_obc_hk_params,
          {.ptr = &param_obc_mode}, {.ptr = &param_obc_obt}, {.ptr = &param_obc_wd_status},
          {.ptr = &param_obc_mem_pct}, {.ptr = &param_obc_health},
          {.ptr = &param_obc_reset_count}, {.ptr = &param_obc_cpu_load});

/* AOCS HK (set_id=4): gains as IEEE 754 floats */
static float hk_bdot_gain = 0.0f;
static float hk_adcs_kp   = 0.0f;
static float hk_adcs_kd   = 0.0f;
HK_PARAMS(aocs_hk_params, {.ptr = &hk_bdot_gain}, {.ptr = &hk_adcs_kp}, {.ptr = &hk_adcs_kd});

/* AOCS state HK (set_id=6): live attitude state as IEEE 754 floats */
static float    hk_aocs_err   = 0.0f;  /* aocs_angle_err_rad */
static float    hk_aocs_omega = 0.0f;  /* aocs_omega_mag     */
static uint8_t  hk_aocs_ctrl  = 0;     /* SRDB_ENUM_AOCS_CONTROLLER_*        */
HK_PARAMS(aocs_state_hk_params,
          {.ptr = &hk_aocs_err}, {.ptr = &hk_aocs_omega}, {.ptr = &hk_aocs_ctrl});

/* AOCS pointing HK (set_id=8, #175): mode, target quaternion, error */
static uint8_t hk_point_mode = OBSW_POINTING_NADIR; /* SRDB_ENUM_AOCS_POINTING_MODE_* */
static float   hk_target_q[4] = {1.0f, 0.0f, 0.0f, 0.0f};
HK_PARAMS(aocs_pointing_hk_params,
          {.ptr = &hk_point_mode}, {.ptr = &hk_target_q[0]}, {.ptr = &hk_target_q[1]},
          {.ptr = &hk_target_q[2]}, {.ptr = &hk_target_q[3]}, {.ptr = &hk_aocs_err});

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
_Static_assert(ARRAY_LEN(nominal_hk_params) == SRDB_HK_NOMINAL_HK_PARAM_COUNT, "nominal_hk layout");
_Static_assert(ARRAY_LEN(fdir_hk_params) == SRDB_HK_FDIR_HK_PARAM_COUNT, "fdir_hk layout");
_Static_assert(ARRAY_LEN(dhs_obc_hk_params) == SRDB_HK_DHS_OBC_HK_PARAM_COUNT, "dhs_obc_hk layout");
_Static_assert(ARRAY_LEN(aocs_hk_params) == SRDB_HK_AOCS_HK_PARAM_COUNT, "aocs_hk layout");
_Static_assert(ARRAY_LEN(aocs_state_hk_params) == SRDB_HK_AOCS_STATE_HK_PARAM_COUNT,
               "aocs_state_hk layout");
_Static_assert(ARRAY_LEN(aocs_pointing_hk_params) == SRDB_HK_AOCS_POINTING_HK_PARAM_COUNT,
               "aocs_pointing_hk layout");
_Static_assert(OBSW_POINTING_NADIR == SRDB_ENUM_AOCS_POINTING_MODE_NADIR &&
               OBSW_POINTING_INERTIAL == SRDB_ENUM_AOCS_POINTING_MODE_INERTIAL,
               "aocs_pointing_mode enumeration");

/* 6 static sets plus free slots and a parameter pool for TC(3,1) */
#define HK_STATIC_SETS 6U
#define HK_SET_SLOTS   (HK_STATIC_SETS + 4U)
static obsw_s3_param_t hk_define_pool[32];

static obsw_s3_set_t hk_sets[HK_SET_SLOTS] = {
    {.set_id = SRDB_HK_NOMINAL_HK, .params = nominal_hk_params,
     .param_count = SRDB_HK_NOMINAL_HK_PARAM_COUNT, .interval_ticks = 10, .countdown = 10, .enabled = true},
    {.set_id = SRDB_HK_FDIR_HK, .params = fdir_hk_params,
     .param_count = SRDB_HK_FDIR_HK_PARAM_COUNT, .interval_ticks = 60, .countdown = 60, .enabled = true},
    {.set_id = SRDB_HK_DHS_OBC_HK, .params = dhs_obc_hk_params,
     .param_count = SRDB_HK_DHS_OBC_HK_PARAM_COUNT, .interval_ticks = 10, .countdown = 10, .enabled = true},
    {.set_id = SRDB_HK_AOCS_HK, .params = aocs_hk_params,
     .param_count = SRDB_HK_AOCS_HK_PARAM_COUNT, .interval_ticks = 5,  .countdown = 5,  .enabled = true},
    {.set_id = SRDB_HK_AOCS_STATE_HK, .params = aocs_state_hk_params,
     .param_count = SRDB_HK_AOCS_STATE_HK_PARAM_COUNT, .interval_ticks = 5,  .countdown = 5,  .enabled = true},
    {.set_id = SRDB_HK_AOCS_POINTING_HK, .params = aocs_pointing_hk_params,
     .param_count = SRDB_HK_AOCS_POINTING_HK_PARAM_COUNT, .interval_ticks = 5, .countdown = 5, .enabled = true},
};

/* SRDB widths for the boot-time sets above, in the same order */
static const uint8_t hk_sizes_nominal[]    = SRDB_HK_NOMINAL_HK_SIZES;
static const uint8_t hk_sizes_fdir[]       = SRDB_HK_FDIR_HK_SIZES;
static const uint8_t hk_sizes_dhs_obc[]    = SRDB_HK_DHS_OBC_HK_SIZES;
static const uint8_t hk_sizes_aocs[]       = SRDB_HK_AOCS_HK_SIZES;
static const uint8_t hk_sizes_aocs_state[] = SRDB_HK_AOCS_STATE_HK_SIZES;
static const uint8_t hk_sizes_aocs_point[] = SRDB_HK_AOCS_POINTING_HK_SIZES;
static const uint8_t *const hk_sizes[HK_STATIC_SETS] = {
    hk_sizes_nominal, hk_sizes_fdir, hk_sizes_dhs_obc, hk_sizes_aocs, hk_sizes_aocs_state,
    hk_sizes_aocs_point,
};

/* ------------------------------------------------------------------ */
/* S8 function table                                                   */
/* ------------------------------------------------------------------ */

static int fn_recover_nominal(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)args; (void)args_len;
    obsw_fsm_to_nominal((obsw_fsm_ctx_t *)ctx);
    fprintf(stderr, "[OBSW] Recovered to NOMINAL\n");
    return 0;
}

static int fn_request_safe(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)args; (void)args_len;
    obsw_fsm_to_safe((obsw_fsm_ctx_t *)ctx);
    fprintf(stderr, "[OBSW] Ground-commanded to SAFE\n");
    return 0;
}

static int fn_request_standby(const uint8_t *args, uint8_t args_len, void *ctx)
{
    (void)args; (void)args_len;
    obsw_fsm_to_standby((obsw_fsm_ctx_t *)ctx);
    fprintf(stderr, "[OBSW] Ground-commanded to STANDBY\n");
    return 0;
}

#ifdef OBSW_ENABLE_ORBITFABRIC_CONTRACT
#define OBSW_OF_S8_FN_REPORT_VOLTAGE_OUT_OF_BOUNDS 0x5001U

static int fn_of_report_voltage_out_of_bounds(const uint8_t *args,
                                              uint8_t args_len,
                                              void *ctx)
{
    (void)args;

    if (args_len != 0U)
        return -1;

    int rc = obsw_s5_report((obsw_s5_ctx_t *)ctx,
                            OBSW_S5_MEDIUM,
                            OF_EVENT_VOLTAGE_OUT_OF_BOUNDS,
                            NULL,
                            0U);
    if (rc == OBSW_PUS_TM_OK) {
        fprintf(stderr,
                "[OBSW] OrbitFabric: OF_EVENT_VOLTAGE_OUT_OF_BOUNDS -> TM(5,3)\n");
        return 0;
    }

    fprintf(stderr,
            "[OBSW] OrbitFabric: OF_EVENT_VOLTAGE_OUT_OF_BOUNDS report failed: %d\n",
            rc);
    return -1;
}
#endif

static obsw_s8_entry_t s8_table[] = {
    {.function_id = OBSW_S8_FN_RECOVER_NOMINAL, .fn = fn_recover_nominal, .ctx = &fsm_ctx},
    {.function_id = OBSW_S8_FN_REQUEST_SAFE,    .fn = fn_request_safe,    .ctx = &fsm_ctx},
    {.function_id = OBSW_S8_FN_REQUEST_STANDBY, .fn = fn_request_standby, .ctx = &fsm_ctx},
    {.function_id = OBSW_S8_FN_SET_POINTING,    .fn = obsw_pointing_s8_set,   .ctx = &pointing,
     .check = obsw_pointing_s8_check},
    {.function_id = OBSW_S8_FN_START_BURN,      .fn = obsw_thruster_s8_start, .ctx = &thruster,
     .check = obsw_thruster_s8_check_start},
    {.function_id = OBSW_S8_FN_STOP_BURN,       .fn = obsw_thruster_s8_stop,  .ctx = &thruster,
     .check = obsw_thruster_s8_check_stop},
#ifdef OBSW_ENABLE_ORBITFABRIC_CONTRACT
    {.function_id = OBSW_OF_S8_FN_REPORT_VOLTAGE_OUT_OF_BOUNDS,
     .fn = fn_of_report_voltage_out_of_bounds, .ctx = &s5_ctx},
#endif
};

/* ------------------------------------------------------------------------ */
/* Static parameter table for S20. IDs match SRDB parameters.yaml.          */
/* Values are initialised to zero — the ground can set them via TC(20,1).   */
/* ------------------------------------------------------------------------ */

/* One table row. The type comes from the generated SRDB header, so the
 * numeric interpretation (S12 limit checks) cannot drift from the SRDB. */
#define S20_ROW(NAME, ...)                                                     \
    {.param_id = SRDB_PARAM_##NAME, .value = {__VA_ARGS__},                    \
     .type = SRDB_PARAM_##NAME##_S20_TYPE}

static obsw_s20_param_t s20_params[] = {
    S20_ROW(OBC_TEMPERATURE, .i32 = 0),
    S20_ROW(OBC_VOLTAGE_3V3, .u32 = 3300),
    S20_ROW(OBC_VOLTAGE_5V, .u32 = 5000),
    S20_ROW(OBC_UPTIME, .u32 = 0),
    S20_ROW(SAFE_MODE_ENTRY_COUNT, .u32 = 0),
    S20_ROW(WATCHDOG_KICK_COUNT, .u32 = 0),
    S20_ROW(WATCHDOG_TICKS_REMAINING, .u32 = 30),
    S20_ROW(BDOT_GAIN, .f32 = 1.0e4f),
    S20_ROW(BDOT_HPF_TAU, .f32 = 15.0f),
    S20_ROW(ADCS_KP, .f32 = 0.5f),
    S20_ROW(ADCS_KD, .f32 = 0.1f),
    /* Orbit and dynamics configuration (#68) — readable via TC(20,3) */
    S20_ROW(ORBIT_ALTITUDE_KM, .f32 = 550.0f),
    S20_ROW(ORBIT_INCLINATION_DEG, .f32 = 97.4f),
    S20_ROW(SC_INERTIA_XX, .f32 = 2.0e-3f),
    S20_ROW(SC_INERTIA_YY, .f32 = 2.5e-3f),
    S20_ROW(SC_INERTIA_ZZ, .f32 = 1.5e-3f),
    S20_ROW(MTQ_MAX_DIPOLE, .f32 = 10.0f),
    S20_ROW(THRUSTER_MAX_FORCE, .f32 = 1.0f),
    S20_ROW(SC_OMEGA_X0, .f32 = 0.5f),
    S20_ROW(SC_OMEGA_Y0, .f32 = 0.5f),
    S20_ROW(SC_OMEGA_Z0, .f32 = 0.5f),
};

static float s20_get_f32(uint16_t param_id, float default_val)
{
    for (size_t i = 0; i < sizeof(s20_params) / sizeof(s20_params[0]); i++) {
        if (s20_params[i].param_id == param_id)
            return s20_params[i].value.f32;
    }
    return default_val;
}

/* ------------------------------------------------------------------ */
/* FDIR                                                                */
/* ------------------------------------------------------------------ */

static void on_enter_safe(void *ctx) {
    (void)ctx;
    param_safe_entry_count++;
    obsw_pointing_reset(&pointing); /* leaving SAFE never reuses an old target (#175) */
    fprintf(stderr, "[OBSW] Entered SAFE mode\n");
}

/* Mode-transition events, reported as the FreeRTOS Mode Manager does
 * (src/task/mode.c): compare the mode with the last one reported, after every
 * TC and every control tick. They go through their own S5 context with no
 * FSM, so reporting safe_mode_entry (HIGH) can never command a transition. */
static obsw_s5_ctx_t   mode_s5_ctx = {0};
static obsw_fsm_mode_t mode_reported;

static void report_mode_change(void)
{
    obsw_fsm_mode_t cur = obsw_fsm_mode(&fsm_ctx);
    if (cur == mode_reported)
        return;
    switch (cur) {
    case OBSW_FSM_SAFE:
        (void)obsw_s5_report(&mode_s5_ctx, OBSW_S5_HIGH, SRDB_EVENT_SAFE_MODE_ENTRY, NULL, 0);
        break;
    case OBSW_FSM_NOMINAL:
        (void)obsw_s5_report(&mode_s5_ctx, OBSW_S5_INFO, SRDB_EVENT_NOMINAL_ENTRY, NULL, 0);
        break;
    case OBSW_FSM_STANDBY:
        (void)obsw_s5_report(&mode_s5_ctx, OBSW_S5_INFO, SRDB_EVENT_STANDBY_ENTRY, NULL, 0);
        break;
    default:
        break;
    }
    mode_reported = cur;
}

/* TM time. Every service context stamps its packets with its own timestamp
 * field, which the caller keeps current: all of them are set here, from the
 * whole seconds of OBT, so none can be forgotten at a call site. Called after
 * every OBT change (control tick, TC(9,128)). */
static void stamp_tm_time(void)
{
    uint32_t now = obsw_obt_seconds(&obt);
    s1_ctx.timestamp      = now;
    s3_ctx.timestamp      = now;
    s5_ctx.timestamp      = now;
    mode_s5_ctx.timestamp = now;
    s6_ctx.timestamp      = now;
    s17_ctx.timestamp     = now;
    s20_ctx.timestamp     = now;
}

static void on_watchdog_expiry(void *ctx) {
    obsw_s5_report((obsw_s5_ctx_t *)ctx,
                   OBSW_S5_HIGH, SRDB_EVENT_WATCHDOG_EXPIRY, NULL, 0);
}

/* telecommands.yaml safe_allowed: TC(17,1), (8,1), (9,128), (20,3) */
static const obsw_fsm_tc_entry_t safe_whitelist[] = SRDB_SAFE_TC_WHITELIST;

static obsw_tc_route_t routes[] = {
    {.apid = 0xFFFF, .service = 17, .subservice = 1,
     .handler = obsw_s17_ping, .ctx = &s17_ctx},
    {.apid = 0xFFFF, .service = 8,  .subservice = 1,
     .handler = obsw_s8_perform, .ctx = &s8_ctx},
    {.apid = 0xFFFF, .service = 3,  .subservice = 1,
     .handler = obsw_s3_define, .ctx = &s3_ctx},
    {.apid = 0xFFFF, .service = 3,  .subservice = 3,
     .handler = obsw_s3_delete, .ctx = &s3_ctx},
    {.apid = 0xFFFF, .service = 3,  .subservice = 5,
     .handler = obsw_s3_enable, .ctx = &s3_ctx},
    {.apid = 0xFFFF, .service = 3,  .subservice = 6,
     .handler = obsw_s3_disable, .ctx = &s3_ctx},
    {.apid = 0xFFFF, .service = 20, .subservice = 1,
     .handler = obsw_s20_set, .ctx = &s20_ctx},
    {.apid = 0xFFFF, .service = 20, .subservice = 3,
     .handler = obsw_s20_get, .ctx = &s20_ctx},
    {.apid = 0xFFFF, .service = SRDB_TC_SET_OBT_SVC, .subservice = SRDB_TC_SET_OBT_SUBSVC,
     .handler = obsw_s9_set_obt, .ctx = &s9_ctx},
    /* S6 is not in the SAFE whitelist: memory TCs need NOMINAL */
    {.apid = 0xFFFF, .service = 6,  .subservice = 2,
     .handler = obsw_s6_load, .ctx = &s6_ctx},
    {.apid = 0xFFFF, .service = 6,  .subservice = 5,
     .handler = obsw_s6_check, .ctx = &s6_ctx},
    {.apid = 0xFFFF, .service = 6,  .subservice = 9,
     .handler = obsw_s6_dump, .ctx = &s6_ctx},
    {.apid = 0xFFFF, .service = 12, .subservice = 1,
     .handler = obsw_s12_enable, .ctx = &s12_ctx},
    {.apid = 0xFFFF, .service = 12, .subservice = 2,
     .handler = obsw_s12_disable, .ctx = &s12_ctx},
    {.apid = 0xFFFF, .service = 12, .subservice = 3,
     .handler = obsw_s12_add, .ctx = &s12_ctx},
    {.apid = 0xFFFF, .service = 12, .subservice = 4,
     .handler = obsw_s12_delete, .ctx = &s12_ctx},
    {.apid = 0xFFFF, .service = 12, .subservice = 5,
     .handler = obsw_s12_delete_all, .ctx = &s12_ctx},
    {.apid = 0xFFFF, .service = 11, .subservice = 4,
     .handler = obsw_s11_insert, .ctx = &s11_ctx},
    {.apid = 0xFFFF, .service = 11, .subservice = 5,
     .handler = obsw_s11_delete, .ctx = &s11_ctx},
    {.apid = 0xFFFF, .service = 11, .subservice = 6,
     .handler = obsw_s11_delete_all, .ctx = &s11_ctx},
    {.apid = 0xFFFF, .service = 11, .subservice = 17,
     .handler = obsw_s11_enable, .ctx = &s11_ctx},
    {.apid = 0xFFFF, .service = 11, .subservice = 18,
     .handler = obsw_s11_disable, .ctx = &s11_ctx},
    {.apid = 0xFFFF, .service = 19, .subservice = 1,
     .handler = obsw_s19_add, .ctx = &s19_ctx},
    {.apid = 0xFFFF, .service = 19, .subservice = 2,
     .handler = obsw_s19_delete, .ctx = &s19_ctx},
    {.apid = 0xFFFF, .service = 19, .subservice = 3,
     .handler = obsw_s19_delete_all, .ctx = &s19_ctx},
    {.apid = 0xFFFF, .service = 19, .subservice = 4,
     .handler = obsw_s19_enable, .ctx = &s19_ctx},
    {.apid = 0xFFFF, .service = 19, .subservice = 5,
     .handler = obsw_s19_disable, .ctx = &s19_ctx},
};

#ifdef OBSW_ENABLE_ORBITFABRIC_CONTRACT
static void configure_orbitfabric_contract_routes(void)
{
    obsw_of_tc_route_t of_route = {0};

    if (obsw_of_tc_route_for_command(OF_CMD_PING, &of_route) != 0) {
        fprintf(stderr, "[OBSW] OrbitFabric: OF_CMD_PING not mapped\n");
        return;
    }

    size_t n = sizeof(routes) / sizeof(routes[0]);
    for (size_t i = 0; i < n; i++) {
        if (routes[i].service == 17U && routes[i].subservice == 1U) {
            routes[i].apid       = of_route.apid;
            routes[i].service    = of_route.service;
            routes[i].subservice = of_route.subservice;
            fprintf(stderr, "[OBSW] OrbitFabric: OF_CMD_PING -> TC(%u,%u)\n",
                    (unsigned)of_route.service, (unsigned)of_route.subservice);
            return;
        }
    }

    fprintf(stderr, "[OBSW] OrbitFabric: TC(17,1) route not found in table\n");
}
#else
static void configure_orbitfabric_contract_routes(void) {}
#endif

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

int main(void)
{
    obsw_tm_store_init(&tm_store);

    /* FSM */
    obsw_fsm_config_t fsm_cfg = {
        .on_enter_safe     = on_enter_safe,
        .on_exit_safe      = NULL,
        .hook_ctx          = NULL,
        .safe_tc_whitelist = safe_whitelist,
        .whitelist_len     = SRDB_SAFE_TC_COUNT,
    };
    obsw_pointing_init(&pointing);
    obsw_fsm_init(&fsm_ctx, &fsm_cfg);
    obsw_thruster_init(&thruster, s20_get_f32(SRDB_PARAM_THRUSTER_MAX_FORCE, 1.0f),
                       thruster_allowed, &fsm_ctx);
    obsw_fsm_to_safe(&fsm_ctx);   /* sim skips STANDBY auto-timeout; start in SAFE */
    mode_reported = obsw_fsm_mode(&fsm_ctx); /* the boot mode is not a transition */

    /* PUS service contexts */
    s1_ctx.tm_store = &tm_store;
    s1_ctx.apid     = SRDB_APID_DEFAULT;

    s3_ctx.tm_store  = &tm_store;
    s3_ctx.s1        = &s1_ctx;
    s3_ctx.apid      = SRDB_APID_DEFAULT;
    s3_ctx.sets      = hk_sets;
    s3_ctx.set_count = HK_STATIC_SETS;
    for (uint8_t i = 0; i < HK_STATIC_SETS; i++) {
        if (!obsw_s3_bind_sizes(&hk_sets[i], hk_sizes[i], hk_sets[i].param_count)) {
            fprintf(stderr, "[OBSW] HK set %u does not match the SRDB layout\n",
                    (unsigned)hk_sets[i].set_id);
            return 1;
        }
    }
    s3_ctx.set_capacity    = HK_SET_SLOTS;
    s3_ctx.param_pool      = hk_define_pool;
    s3_ctx.param_pool_len  = sizeof(hk_define_pool) / sizeof(hk_define_pool[0]);
    s3_ctx.param_table     = s20_params;
    s3_ctx.param_table_len = sizeof(s20_params) / sizeof(s20_params[0]);

    s5_ctx.tm_store           = &tm_store;
    s5_ctx.apid               = SRDB_APID_DEFAULT;
    s5_ctx.fsm                = (struct obsw_fsm_ctx *)&fsm_ctx;
    {
        static const uint16_t ids[] = SRDB_SAFE_TRIGGER_IDS;
        _Static_assert(SRDB_SAFE_TRIGGER_COUNT <= OBSW_S5_MAX_SAFE_TRIGGERS,
                       "SRDB safe-trigger list does not fit obsw_s5_ctx_t");
        (void)obsw_s5_set_safe_triggers(&s5_ctx, ids, SRDB_SAFE_TRIGGER_COUNT);
    }

    s17_ctx.tm_store = &tm_store;
    s17_ctx.s1       = &s1_ctx;
    s17_ctx.apid     = SRDB_APID_DEFAULT;

    s9_ctx.s1        = &s1_ctx;

    s6_ctx.tm_store     = &tm_store;
    s6_ctx.s1           = &s1_ctx;
    s6_ctx.apid         = SRDB_APID_DEFAULT;
    s6_ctx.regions      = s6_regions;
    s6_ctx.region_count = (uint8_t)(sizeof(s6_regions) / sizeof(s6_regions[0]));

    s8_ctx.tm_store  = &tm_store;
    s8_ctx.s1        = &s1_ctx;
    s8_ctx.apid      = SRDB_APID_DEFAULT;
    s8_ctx.table   = s8_table;
    s8_ctx.table_len = sizeof(s8_table) / sizeof(s8_table[0]);

    s20_ctx.tm_store    = &tm_store;
    s20_ctx.s1          = &s1_ctx;
    s20_ctx.apid        = SRDB_APID_DEFAULT;
    s20_ctx.table       = s20_params;
    s20_ctx.table_len   = sizeof(s20_params) / sizeof(s20_params[0]);

    /* S12 limit checks on S20 parameters; events go through s5_ctx, so a
     * HIGH event on the safe-trigger list commands SAFE */
    obsw_s12_init(&s12_ctx, &s1_ctx, &s5_ctx, s20_params, (uint8_t)s20_ctx.table_len,
                  s12_defs, (uint8_t)(sizeof(s12_defs) / sizeof(s12_defs[0])));

    /* S19: every S5 event (watchdog, S12, ...) can trigger a stored TC */
    obsw_s19_init(&s19_ctx, &s1_ctx, s19_defs, (uint8_t)(sizeof(s19_defs) / sizeof(s19_defs[0])));
    s5_ctx.on_event     = obsw_s19_on_event;
    s5_ctx.on_event_ctx = &s19_ctx;

    /* Mode events: fsm stays NULL (no re-trigger); S19 reacts to them too */
    mode_s5_ctx.tm_store     = &tm_store;
    mode_s5_ctx.apid         = SRDB_APID_DEFAULT;
    mode_s5_ctx.on_event     = obsw_s19_on_event;
    mode_s5_ctx.on_event_ctx = &s19_ctx;

    obsw_s11_init(&s11_ctx, &s1_ctx, s11_acts, (uint8_t)(sizeof(s11_acts) / sizeof(s11_acts[0])));

    /* Watchdog */
    obsw_wd_init(&wd_ctx, 30, on_watchdog_expiry, &s5_ctx);

    /* Dispatcher */
    configure_orbitfabric_contract_routes();
    obsw_tc_dispatcher_t dispatcher;
    obsw_tc_dispatcher_init(&dispatcher,
                            routes, sizeof(routes) / sizeof(routes[0]),
                            obsw_s1_dispatch_responder, &s1_ctx);
    obsw_tc_dispatcher_set_gate(&dispatcher, obsw_fsm_tc_gate, &fsm_ctx);

    /* B-dot AOCS */
    obsw_bdot_ctx_t bdot_ctx;
    obsw_bdot_config_t bdot_cfg = {
        .gain       = 1.0e4f,
        .max_dipole = 10.0f,
        .hpf_tau    = s20_get_f32(SRDB_PARAM_BDOT_HPF_TAU, 15.0f),
    };
    obsw_bdot_init(&bdot_ctx, &bdot_cfg);

    obsw_adcs_ctx_t adcs_ctx;
    obsw_adcs_config_t adcs_cfg = {
        .kp         = 0.5f,
        .kd         = 0.1f,
        .max_torque = 0.2f,   /* 0.2 Nm matches Kp=0.5 linear regime up to ~47° error */
    };
    obsw_adcs_init(&adcs_ctx, &adcs_cfg);

    float last_sim_time = 0.0f;

    fprintf(stderr,
            "[OBSW] Host sim started (wire protocol v%u).\n",
            (unsigned)OBSW_WIRE_PROTOCOL_VERSION);
    fprintf(stderr, "[OBSW] openobsw v%s\n", OBSW_VERSION_STRING);
    fprintf(stderr, "[OBSW] SRDB version: %s\n", SRDB_VERSION);

    uint8_t frame[1024];
    while (1)
    {
        uint16_t frame_len = 0;
        uint8_t  type      = obsw_sim_read_frame(frame, sizeof(frame), &frame_len);

        if (type == 0)
            break;

        if (type == OBSW_FRAME_TC) {
            int rc = obsw_tc_dispatcher_feed(&dispatcher, frame, frame_len);
            if (rc == OBSW_TC_ERR_NO_ROUTE)
                fprintf(stderr, "[OBSW] No route for TC\n");
            else if (rc == OBSW_TC_ERR_GATED)
                fprintf(stderr, "[OBSW] TC not allowed in current mode\n");
            else if (rc == OBSW_TC_ERR_CRC)
                fprintf(stderr, "[OBSW] TC packet CRC mismatch\n");
            else if (rc != OBSW_TC_OK)
                fprintf(stderr, "[OBSW] Dispatcher error: %d\n", rc);

            stamp_tm_time();      /* TC(9,128) may have set OBT */
            report_mode_change(); /* e.g. TC(8,1): event follows its S1 reports */
            /* A TC(20,1) on the limit applies to the next TC, not only the next tick */
            thruster.max_force = s20_get_f32(SRDB_PARAM_THRUSTER_MAX_FORCE, 1.0f);

            /* Drain TM generated by this TC */
            {
                uint8_t pkt[OBSW_TM_MAX_PACKET_LEN];
                uint16_t plen = 0;
                while (obsw_tm_store_dequeue(&tm_store, pkt, sizeof(pkt), &plen) == OBSW_TM_OK)
                    write_tm_packet(pkt, plen);
            }

        } else if (type == OBSW_FRAME_SENSOR) {
            obsw_sensor_frame_t sensor;
            if (!obsw_sim_parse_sensor(frame, frame_len, &sensor)) {
                /* A sender on another protocol version: stop rather than run
                 * on without sensors or thermal input */
                fprintf(stderr,
                        "[OBSW] FATAL: sensor frame of %u B, wire protocol v%u expects %u B%s\n",
                        (unsigned)frame_len,
                        (unsigned)OBSW_WIRE_PROTOCOL_VERSION,
                        (unsigned)OBSW_SENSOR_FRAME_LEN,
                        frame_len == OBSW_SENSOR_FRAME_LEN_V3 ? " (v3 sender?)" : "");
                return 2;
            }
            {
                /* Thermal input, before this tick's S12 check and HK */
                if (sensor.thermal_valid)
                    s20_params[0].value.i32 = sensor.obc_temperature_raw; /* obc_temperature */

                /* Due S11 activities, then S19 actions queued by last
                 * tick's events, run before the control step */
                (void)obsw_s11_run(&s11_ctx, &obt, &dispatcher);
                (void)obsw_s19_run(&s19_ctx, &dispatcher);

                float dt = sensor.sim_time - last_sim_time;
                if (dt <= 0.0f) dt = 0.1f;
                last_sim_time = sensor.sim_time;

                obsw_actuator_frame_t act;
                memset(&act, 0, sizeof(act));
                act.sim_time   = sensor.sim_time;
                act.controller = 0;

                /* Three-state mode gate: STANDBY=off, SAFE=bdot, NOMINAL=PD ADCS */
                obsw_fsm_mode_t cur_mode = obsw_fsm_mode(&fsm_ctx);

                /* Sync S20-tunable AOCS gains before each control step */
                adcs_ctx.config.kp          = s20_get_f32(SRDB_PARAM_ADCS_KP,        0.5f);
                adcs_ctx.config.kd          = s20_get_f32(SRDB_PARAM_ADCS_KD,        0.1f);
                bdot_ctx.config.gain        = s20_get_f32(SRDB_PARAM_BDOT_GAIN,      1.0e4f);
                bdot_ctx.config.max_dipole  = s20_get_f32(SRDB_PARAM_MTQ_MAX_DIPOLE, 10.0f);
                bdot_ctx.config.hpf_tau     = s20_get_f32(SRDB_PARAM_BDOT_HPF_TAU,   15.0f);
                thruster.max_force          = s20_get_f32(SRDB_PARAM_THRUSTER_MAX_FORCE, 1.0f);

                /* Thruster force for this tick; zero outside NOMINAL (#180) */
                {
                    float thrust[3];
                    obsw_thruster_step(&thruster, dt, thrust);
                    act.thrust_x = thrust[0];
                    act.thrust_y = thrust[1];
                    act.thrust_z = thrust[2];
                }

                if (cur_mode == OBSW_FSM_NOMINAL && sensor.st_valid && sensor.gyro_valid) {
                    /* Target: nadir from orbital parameters (runtime-tunable via
                     * S20), or the inertial attitude commanded with TC(8,1) fn 4 */
                    {
                        float alt_km  = s20_get_f32(SRDB_PARAM_ORBIT_ALTITUDE_KM,     550.0f);
                        float inc_deg = s20_get_f32(SRDB_PARAM_ORBIT_INCLINATION_DEG,  97.4f);
                        obsw_quat_t q_target;
                        obsw_pointing_target(&pointing, sensor.sim_time, alt_km, inc_deg, &q_target);
                        obsw_adcs_set_target(&adcs_ctx, &q_target);
                        hk_target_q[0] = adcs_ctx.q_cmd.w;
                        hk_target_q[1] = adcs_ctx.q_cmd.x;
                        hk_target_q[2] = adcs_ctx.q_cmd.y;
                        hk_target_q[3] = adcs_ctx.q_cmd.z;
                    }

                    obsw_quat_t q_meas = {
                        sensor.st_q_w, sensor.st_q_x,
                        sensor.st_q_y, sensor.st_q_z
                    };
                    float omega[3] = {
                        sensor.gyro_x, sensor.gyro_y, sensor.gyro_z
                    };
                    obsw_adcs_output_t adcs_out;
                    if (obsw_adcs_step(&adcs_ctx, &q_meas, omega, &adcs_out)) {
                        act.rw_torque_x = adcs_out.torque_cmd[0];
                        act.rw_torque_y = adcs_out.torque_cmd[1];
                        act.rw_torque_z = adcs_out.torque_cmd[2];
                        act.controller  = 1;
                        fprintf(stderr,
                            "[OBSW] adcs err=%.1f° tau=[%.3e,%.3e,%.3e] Nm\n",
                            adcs_out.angle_err_rad * (180.0f / 3.14159265f),
                            act.rw_torque_x, act.rw_torque_y, act.rw_torque_z);

                        /* Update AOCS state HK (set_id=6) */
                        hk_aocs_err   = adcs_out.angle_err_rad;
                        hk_aocs_omega = sqrtf(omega[0]*omega[0] + omega[1]*omega[1] + omega[2]*omega[2]);
                        hk_aocs_ctrl  = SRDB_ENUM_AOCS_CONTROLLER_PD;
                    }
                } else if (cur_mode == OBSW_FSM_SAFE && sensor.mag_valid) {
                    float b[3] = {sensor.mag_x, sensor.mag_y, sensor.mag_z};
                    obsw_bdot_output_t bdot_out;
                    obsw_bdot_step(&bdot_ctx, b, dt, &bdot_out);
                    act.mtq_dipole_x = bdot_out.m_cmd[0];
                    act.mtq_dipole_y = bdot_out.m_cmd[1];
                    act.mtq_dipole_z = bdot_out.m_cmd[2];
                    act.controller   = 0;
                    hk_aocs_ctrl     = SRDB_ENUM_AOCS_CONTROLLER_BDOT;
                    /* Issue #70: log raw and HPF-filtered dB/dt to quantify orbital aliasing */
                    float dbdt_raw_mag = sqrtf(
                        bdot_out.dbdt[0]*bdot_out.dbdt[0] +
                        bdot_out.dbdt[1]*bdot_out.dbdt[1] +
                        bdot_out.dbdt[2]*bdot_out.dbdt[2]);
                    float dbdt_filt_mag = sqrtf(
                        bdot_out.dbdt_filt[0]*bdot_out.dbdt_filt[0] +
                        bdot_out.dbdt_filt[1]*bdot_out.dbdt_filt[1] +
                        bdot_out.dbdt_filt[2]*bdot_out.dbdt_filt[2]);
                    fprintf(stderr,
                        "[OBSW] bdot raw=[%.3e,%.3e,%.3e] T/s |raw|=%.3e"
                        " filt=[%.3e,%.3e,%.3e] T/s |filt|=%.3e"
                        " m=[%.3e,%.3e,%.3e] Am2\n",
                        bdot_out.dbdt[0], bdot_out.dbdt[1], bdot_out.dbdt[2],
                        dbdt_raw_mag,
                        bdot_out.dbdt_filt[0], bdot_out.dbdt_filt[1], bdot_out.dbdt_filt[2],
                        dbdt_filt_mag,
                        act.mtq_dipole_x, act.mtq_dipole_y, act.mtq_dipole_z);
                } else {
                    hk_aocs_ctrl = SRDB_ENUM_AOCS_CONTROLLER_OFF; /* STANDBY or sensors invalid */
                }

                hk_obc_temperature    = (int16_t)s20_params[0].value.i32;
                hk_obc_v3v3           = (uint16_t)s20_params[1].value.u32;
                hk_obc_v5v            = (uint16_t)s20_params[2].value.u32;
                hk_obc_uptime         = (uint32_t)sensor.sim_time;
                hk_wd_ticks_remaining = wd_ctx.countdown;
                hk_point_mode         = pointing.mode;

                s20_params[3].value.u32 = (uint32_t)sensor.sim_time;         /* obc_uptime */
                s20_params[4].value.u32 = (uint32_t)param_safe_entry_count;  /* safe_mode_entry_count */
                s20_params[5].value.u32 = param_wd_kick_count;               /* watchdog_kick_count */

                /* Sync AOCS HK gains for TM(3,25) set_id=4 */
                hk_bdot_gain = s20_get_f32(SRDB_PARAM_BDOT_GAIN, 1.0e4f);
                hk_adcs_kp   = s20_get_f32(SRDB_PARAM_ADCS_KP,   0.5f);
                hk_adcs_kd   = s20_get_f32(SRDB_PARAM_ADCS_KD,   0.1f);

                /* DHS OBC HK — live state for TM(3,25) set_id=3. obc_mode uses the
                 * SRDB enumeration, not obsw_fsm_mode_t's values (NOMINAL=0). */
                param_obc_mode = (cur_mode == OBSW_FSM_STANDBY) ? SRDB_ENUM_OBC_MODE_STANDBY :
                                 (cur_mode == OBSW_FSM_SAFE)    ? SRDB_ENUM_OBC_MODE_SAFE :
                                                                  SRDB_ENUM_OBC_MODE_NOMINAL;
                obsw_obt_advance(&obt, (uint32_t)(dt * 1000.0f + 0.5f));
                param_obc_obt       = obsw_obt_seconds(&obt);
                param_obc_wd_status = SRDB_ENUM_OBC_WATCHDOG_STATUS_NOMINAL; /* kicked each tick */

                stamp_tm_time(); /* this tick's HK and events carry the new OBT */
                obsw_wd_kick(&wd_ctx);
                obsw_s12_check(&s12_ctx);
                report_mode_change(); /* S11/S19 actions, watchdog, S12 safe trigger */
                obsw_s3_tick(&s3_ctx);

                /* Drain all TM of this tick, HK and S12 events included, so it
                 * leaves before this tick's end-of-tick marker */
                {
                    uint8_t pkt[OBSW_TM_MAX_PACKET_LEN];
                    uint16_t plen = 0;
                    while (obsw_tm_store_dequeue(&tm_store, pkt, sizeof(pkt), &plen) == OBSW_TM_OK)
                        write_tm_packet(pkt, plen);
                }
                write_actuator_frame(&act);
            }
        }
        write_sync_byte();
    }

    fprintf(stderr, "[OBSW] Sim terminated.\n");
    return 0;
}
