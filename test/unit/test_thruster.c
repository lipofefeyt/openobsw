#include "unity.h"
#include "obsw/aocs/thruster.h"
#include <math.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static obsw_thruster_ctx_t t;
static bool allow = true;
static bool allowed_cb(void *ctx)
{
    (void)ctx;
    return allow;
}

static void put_f32(uint8_t *b, float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    b[0] = (uint8_t)(u >> 24);
    b[1] = (uint8_t)(u >> 16);
    b[2] = (uint8_t)(u >> 8);
    b[3] = (uint8_t)u;
}

static void burn_args(uint8_t *a, float dur, float fx, float fy, float fz)
{
    put_f32(&a[0], dur);
    put_f32(&a[4], fx);
    put_f32(&a[8], fy);
    put_f32(&a[12], fz);
}

static void setup(void)
{
    allow = true;
    obsw_thruster_init(&t, 1.0f, allowed_cb, NULL);
}

/* @verifies OBSW-SRS-209 */
void test_valid_burn_gives_force_for_its_duration_then_zero(void)
{
    uint8_t a[16];
    float f[3];
    setup();
    burn_args(a, 1.0f, 0.5f, -0.25f, 1.0f);
    TEST_ASSERT_EQUAL_INT(0, obsw_thruster_start(&t, a, sizeof(a)));

    for (int k = 0; k < 10; k++) { /* 10 steps of 0.1 s */
        obsw_thruster_step(&t, 0.1f, f);
        TEST_ASSERT_EQUAL_FLOAT(0.5f, f[0]);
        TEST_ASSERT_EQUAL_FLOAT(-0.25f, f[1]);
        TEST_ASSERT_EQUAL_FLOAT(1.0f, f[2]);
    }
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[0]);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[2]);
    TEST_ASSERT_FALSE(t.active);
}

/* Duration not a multiple of the step: the last step carries the remainder */
/* @verifies OBSW-SRS-209 */
void test_partial_last_step_keeps_the_impulse(void)
{
    uint8_t a[16];
    float f[3], impulse = 0.0f;
    setup();
    burn_args(a, 0.25f, 1.0f, 0.0f, 0.0f);
    (void)obsw_thruster_start(&t, a, sizeof(a));
    for (int k = 0; k < 5; k++) {
        obsw_thruster_step(&t, 0.1f, f);
        impulse += f[0] * 0.1f;
    }
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.25f, impulse); /* 1 N x 0.25 s */
    TEST_ASSERT_FALSE(t.active);
}

/* @verifies OBSW-SRS-209 */
void test_stop_zeroes_force_on_next_step(void)
{
    uint8_t a[16];
    float f[3];
    setup();
    burn_args(a, 10.0f, 0.0f, 1.0f, 0.0f);
    (void)obsw_thruster_start(&t, a, sizeof(a));
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, f[1]);

    TEST_ASSERT_EQUAL_HEX16(0, obsw_thruster_s8_check_stop(NULL, 0, &t));
    TEST_ASSERT_EQUAL_INT(0, obsw_thruster_s8_stop(NULL, 0, &t));
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[1]);
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_s8_check_stop(a, 1, &t)); /* no args */
}

/* @verifies OBSW-SRS-209 */
void test_invalid_commands_refused_without_force(void)
{
    uint8_t a[17];
    float f[3];
    const float bad[][4] = {
        {0.0f, 0.1f, 0.0f, 0.0f},     /* zero duration     */
        {-1.0f, 0.1f, 0.0f, 0.0f},    /* negative duration */
        {NAN, 0.1f, 0.0f, 0.0f},      /* NaN duration      */
        {INFINITY, 0.1f, 0.0f, 0.0f}, /* infinite duration */
        {1.0f, 1.5f, 0.0f, 0.0f},     /* above the limit   */
        {1.0f, 0.0f, -1.01f, 0.0f},   /* below -limit      */
        {1.0f, 0.0f, 0.0f, NAN},      /* NaN force         */
        {1.0f, INFINITY, 0.0f, 0.0f}, /* infinite force    */
    };
    setup();
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        burn_args(a, bad[i][0], bad[i][1], bad[i][2], bad[i][3]);
        TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_check_start(&t, a, 16));
        TEST_ASSERT_EQUAL_INT(-1, obsw_thruster_start(&t, a, 16));
        obsw_thruster_step(&t, 0.1f, f);
        TEST_ASSERT_EQUAL_FLOAT(0.0f, f[0]);
        TEST_ASSERT_FALSE(t.active);
    }
    burn_args(a, 1.0f, 1.0f, -1.0f, 0.0f); /* exactly at the limit: accepted */
    TEST_ASSERT_EQUAL_HEX16(0, obsw_thruster_check_start(&t, a, 16));
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_check_start(&t, a, 15)); /* short  */
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_check_start(&t, a, 17)); /* long   */
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_check_start(&t, NULL, 16));
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_thruster_check_start(NULL, a, 16));
}

/* @verifies OBSW-SRS-210 */
void test_start_refused_when_not_allowed(void)
{
    uint8_t a[16];
    setup();
    allow = false;
    burn_args(a, 1.0f, 0.1f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_HEX16(0x0007, obsw_thruster_s8_check_start(a, sizeof(a), &t));
    TEST_ASSERT_EQUAL_INT(-1, obsw_thruster_s8_start(a, sizeof(a), &t));
    TEST_ASSERT_FALSE(t.active);
}

/* @verifies OBSW-SRS-210 */
void test_burn_ends_when_no_longer_allowed(void)
{
    uint8_t a[16];
    float f[3];
    setup();
    burn_args(a, 10.0f, 0.2f, 0.0f, 0.0f);
    (void)obsw_thruster_start(&t, a, sizeof(a));
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.2f, f[0]);

    allow = false; /* e.g. SAFE entry */
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[0]);
    TEST_ASSERT_FALSE(t.active);
    allow = true; /* does not resume */
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[0]);
}

/* @verifies OBSW-SRS-209 */
void test_new_start_replaces_burn_and_null_args(void)
{
    uint8_t a[16];
    float f[3];
    setup();
    burn_args(a, 10.0f, 0.2f, 0.0f, 0.0f);
    (void)obsw_thruster_start(&t, a, sizeof(a));
    burn_args(a, 0.1f, 0.0f, 0.0f, -0.3f);
    (void)obsw_thruster_s8_start(a, sizeof(a), &t);
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[0]);
    TEST_ASSERT_EQUAL_FLOAT(-0.3f, f[2]);
    obsw_thruster_step(&t, 0.1f, f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[2]);

    obsw_thruster_step(NULL, 0.1f, f); /* no crash, zero */
    TEST_ASSERT_EQUAL_FLOAT(0.0f, f[2]);
    obsw_thruster_step(&t, 0.1f, NULL);
    obsw_thruster_init(NULL, 1.0f, NULL, NULL);
    obsw_thruster_stop(NULL);

    obsw_thruster_init(&t, 1.0f, NULL, NULL); /* NULL allowed = always */
    burn_args(a, 1.0f, 0.1f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_INT(0, obsw_thruster_start(&t, a, sizeof(a)));
    obsw_thruster_step(&t, 0.0f, f); /* bad dt ends the burn */
    TEST_ASSERT_FALSE(t.active);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_valid_burn_gives_force_for_its_duration_then_zero);
    RUN_TEST(test_partial_last_step_keeps_the_impulse);
    RUN_TEST(test_stop_zeroes_force_on_next_step);
    RUN_TEST(test_invalid_commands_refused_without_force);
    RUN_TEST(test_start_refused_when_not_allowed);
    RUN_TEST(test_burn_ends_when_no_longer_allowed);
    RUN_TEST(test_new_start_replaces_burn_and_null_args);
    return UNITY_END();
}
