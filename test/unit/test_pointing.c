#include "unity.h"
#include "obsw/aocs/pointing.h"
#include <math.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static obsw_pointing_ctx_t p;

static void put_f32(uint8_t *b, float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    b[0] = (uint8_t)(u >> 24);
    b[1] = (uint8_t)(u >> 16);
    b[2] = (uint8_t)(u >> 8);
    b[3] = (uint8_t)u;
}

/* INERTIAL command bytes for q */
static void inertial_args(uint8_t *a, float w, float x, float y, float z)
{
    a[0] = OBSW_POINTING_INERTIAL;
    put_f32(&a[1], w);
    put_f32(&a[5], x);
    put_f32(&a[9], y);
    put_f32(&a[13], z);
}

/* v' = q v q*, for checking where a body axis points in ECI */
static void rotate(const obsw_quat_t *q, const float v[3], float out[3])
{
    obsw_quat_t vq = {0.0f, v[0], v[1], v[2]};
    obsw_quat_t qc = obsw_quat_conjugate(q);
    obsw_quat_t t  = obsw_quat_multiply(q, &vq);
    obsw_quat_t r  = obsw_quat_multiply(&t, &qc);
    out[0] = r.x;
    out[1] = r.y;
    out[2] = r.z;
}

/* @verifies OBSW-SRS-206, OBSW-SRS-207 */
void test_init_and_reset_select_nadir(void)
{
    uint8_t a[17];
    obsw_pointing_init(&p);
    TEST_ASSERT_EQUAL_UINT8(OBSW_POINTING_NADIR, p.mode);

    inertial_args(a, 0.0f, 1.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_INT(0, obsw_pointing_command(&p, a, sizeof(a)));
    TEST_ASSERT_EQUAL_UINT8(OBSW_POINTING_INERTIAL, p.mode);

    obsw_pointing_reset(&p);
    TEST_ASSERT_EQUAL_UINT8(OBSW_POINTING_NADIR, p.mode);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, p.q_inertial.w); /* old target forgotten */

    obsw_pointing_init(NULL); /* no crash */
}

/* @verifies OBSW-SRS-206 */
void test_args_validation(void)
{
    uint8_t a[18];
    const uint8_t nadir[1] = {OBSW_POINTING_NADIR};

    TEST_ASSERT_TRUE(obsw_pointing_args_valid(nadir, 1));
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(nadir, 0));
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(NULL, 1));

    inertial_args(a, 0.5f, 0.5f, 0.5f, 0.5f);
    TEST_ASSERT_TRUE(obsw_pointing_args_valid(a, 17));
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 16)); /* truncated   */
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 18)); /* extra bytes */
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 1));  /* no quaternion */

    a[0] = 2; /* unknown mode */
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
    a[0] = OBSW_POINTING_NADIR; /* NADIR with a quaternion attached */
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
}

/* @verifies OBSW-SRS-206 */
void test_quaternion_must_be_unit_length(void)
{
    uint8_t a[17];

    inertial_args(a, 1.0005f, 0.0f, 0.0f, 0.0f); /* within tolerance */
    TEST_ASSERT_TRUE(obsw_pointing_args_valid(a, 17));
    inertial_args(a, 1.01f, 0.0f, 0.0f, 0.0f);
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
    inertial_args(a, 0.0f, 0.0f, 0.0f, 0.0f);
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
    inertial_args(a, NAN, 0.0f, 0.0f, 0.0f);
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
    inertial_args(a, INFINITY, 0.0f, 0.0f, 0.0f);
    TEST_ASSERT_FALSE(obsw_pointing_args_valid(a, 17));
}

/* @verifies OBSW-SRS-206 */
void test_refused_command_leaves_state_unchanged(void)
{
    uint8_t a[17];
    obsw_pointing_init(&p);
    inertial_args(a, 0.0f, 0.0f, 1.0f, 0.0f);
    TEST_ASSERT_EQUAL_INT(0, obsw_pointing_command(&p, a, sizeof(a)));

    inertial_args(a, 2.0f, 0.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_INT(-1, obsw_pointing_command(&p, a, sizeof(a)));
    TEST_ASSERT_EQUAL_UINT8(OBSW_POINTING_INERTIAL, p.mode);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, p.q_inertial.y);
    TEST_ASSERT_EQUAL_INT(-1, obsw_pointing_command(NULL, a, sizeof(a)));
}

/* @verifies OBSW-SRS-206 */
void test_target_follows_mode(void)
{
    uint8_t a[17];
    obsw_quat_t q, qn;
    obsw_pointing_init(&p);

    obsw_pointing_target(&p, 100.0f, 550.0f, 97.4f, &q);
    obsw_pointing_nadir(100.0f, 550.0f, 97.4f, &qn);
    TEST_ASSERT_EQUAL_FLOAT(qn.w, q.w);
    TEST_ASSERT_EQUAL_FLOAT(qn.z, q.z);

    inertial_args(a, 0.0f, 0.0f, 0.0f, 1.0f);
    (void)obsw_pointing_command(&p, a, sizeof(a));
    obsw_pointing_target(&p, 100.0f, 550.0f, 97.4f, &q);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, q.w);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, q.z);

    /* Back to NADIR by command */
    const uint8_t nadir[1] = {OBSW_POINTING_NADIR};
    TEST_ASSERT_EQUAL_INT(0, obsw_pointing_command(&p, nadir, 1));
    obsw_pointing_target(&p, 100.0f, 550.0f, 97.4f, &q);
    TEST_ASSERT_EQUAL_FLOAT(qn.w, q.w);

    obsw_pointing_target(NULL, 0.0f, 550.0f, 97.4f, &q); /* no crash */
    obsw_pointing_target(&p, 0.0f, 550.0f, 97.4f, NULL);
}

/* Body -z points at the Earth's centre and body +x along the velocity */
/* @verifies OBSW-SRS-206 */
void test_nadir_quaternion_geometry(void)
{
    const float alt = 550.0f, inc_deg = 97.4f;
    const float inc = inc_deg * 3.14159265f / 180.0f;
    const float omega = sqrtf(3.986004418e14f / powf(6.371e6f + alt * 1.0e3f, 3.0f));
    const float minus_z[3] = {0.0f, 0.0f, -1.0f}, plus_x[3] = {1.0f, 0.0f, 0.0f};

    for (int k = 0; k < 8; k++) {
        float t  = (float)k * 700.0f; /* spread over an orbit (~5700 s) */
        float nu = omega * t;
        float r[3] = {cosf(nu), sinf(nu) * cosf(inc), sinf(nu) * sinf(inc)};
        float v[3] = {-sinf(nu), cosf(nu) * cosf(inc), cosf(nu) * sinf(inc)};
        obsw_quat_t q;
        float d[3], x[3];

        obsw_pointing_nadir(t, alt, inc_deg, &q);
        float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.0f, n);

        rotate(&q, minus_z, d);
        rotate(&q, plus_x, x);
        for (int i = 0; i < 3; i++) {
            TEST_ASSERT_FLOAT_WITHIN(1e-4f, -r[i], d[i]);
            TEST_ASSERT_FLOAT_WITHIN(1e-4f, v[i], x[i]);
        }
    }
    obsw_pointing_nadir(0.0f, alt, inc_deg, NULL); /* no crash */
}

/* @verifies OBSW-SRS-206 */
void test_s8_glue(void)
{
    uint8_t a[17];
    obsw_pointing_init(&p);
    inertial_args(a, 0.0f, 1.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_HEX16(0, obsw_pointing_s8_check(a, sizeof(a), &p));
    TEST_ASSERT_EQUAL_INT(0, obsw_pointing_s8_set(a, sizeof(a), &p));
    TEST_ASSERT_EQUAL_UINT8(OBSW_POINTING_INERTIAL, p.mode);
    inertial_args(a, 0.0f, 3.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_HEX16(0x0005, obsw_pointing_s8_check(a, sizeof(a), &p));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_and_reset_select_nadir);
    RUN_TEST(test_args_validation);
    RUN_TEST(test_quaternion_must_be_unit_length);
    RUN_TEST(test_refused_command_leaves_state_unchanged);
    RUN_TEST(test_target_follows_mode);
    RUN_TEST(test_nadir_quaternion_geometry);
    RUN_TEST(test_s8_glue);
    return UNITY_END();
}
