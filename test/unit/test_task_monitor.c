#include "unity.h"
#include "obsw/fdir/task_monitor.h"

void setUp(void) {}
void tearDown(void) {}

static obsw_tmon_t mon;
static volatile uint32_t counts[3];
static const uint32_t deadlines[3] = {5, 5, 15}; /* e.g. AOCS, PUS, MODE */

static void setup_mon(void)
{
    for (int i = 0; i < 3; i++) {
        counts[i] = 0;
    }
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_OK, obsw_tmon_init(&mon, deadlines, counts, 3));
}

/* Every task moves its counter once per tick */
static void all_alive(void)
{
    for (int i = 0; i < 3; i++) {
        counts[i]++;
    }
}

/* @verifies OBSW-SRS-191 */
void test_init_rejects_bad_args(void)
{
    const uint32_t zero[2] = {5, 0};
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_NULL, obsw_tmon_init(NULL, deadlines, counts, 3));
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_NULL, obsw_tmon_init(&mon, NULL, counts, 3));
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_NULL, obsw_tmon_init(&mon, deadlines, NULL, 3));
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_PARAM, obsw_tmon_init(&mon, deadlines, counts, 0));
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_PARAM,
                          obsw_tmon_init(&mon, deadlines, counts, OBSW_TMON_MAX_TASKS + 1U));
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_ERR_PARAM, obsw_tmon_init(&mon, zero, counts, 2));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(NULL, counts));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, NULL));
}

/* @verifies OBSW-SRS-191 */
void test_healthy_tasks_never_reported(void)
{
    setup_mon();
    for (int t = 0; t < 1000; t++) {
        all_alive();
        TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));
    }
}

/* A slow task that moves once within its deadline is not late */
/* @verifies OBSW-SRS-191 */
void test_slow_task_within_deadline_not_reported(void)
{
    setup_mon();
    for (int t = 1; t <= 100; t++) {
        counts[0]++;
        counts[1]++;
        if ((t % 14) == 0) {
            counts[2]++; /* every 14 ticks, deadline 15 */
        }
        TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));
    }
}

/* @verifies OBSW-SRS-191 */
void test_stuck_task_reported_at_its_deadline(void)
{
    setup_mon();
    all_alive();
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));

    /* Task 2 (index 1) stops; deadline 5 ticks */
    for (int t = 1; t < 5; t++) {
        counts[0]++;
        counts[2]++;
        TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));
    }
    counts[0]++;
    counts[2]++;
    TEST_ASSERT_EQUAL_UINT8(2, obsw_tmon_check(&mon, counts));
}

/* @verifies OBSW-SRS-191 */
void test_slow_task_uses_its_own_longer_deadline(void)
{
    setup_mon();
    for (int t = 1; t < 15; t++) {
        counts[0]++;
        counts[1]++;
        TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));
    }
    counts[0]++;
    counts[1]++;
    TEST_ASSERT_EQUAL_UINT8(3, obsw_tmon_check(&mon, counts));
}

/* @verifies OBSW-SRS-191 */
void test_culprit_latched_even_if_task_recovers(void)
{
    setup_mon();
    for (int t = 0; t < 5; t++) {
        TEST_ASSERT_EQUAL_UINT8(t < 4 ? OBSW_TMON_NONE : 1U, obsw_tmon_check(&mon, counts));
    }
    all_alive();
    TEST_ASSERT_EQUAL_UINT8(1, obsw_tmon_check(&mon, counts));
}

/* Counter wrap-around is just another move */
/* @verifies OBSW-SRS-191 */
void test_counter_wrap_counts_as_alive(void)
{
    counts[0] = 0xFFFFFFFFUL;
    counts[1] = 0;
    counts[2] = 0;
    TEST_ASSERT_EQUAL_INT(OBSW_TMON_OK, obsw_tmon_init(&mon, deadlines, counts, 3));
    for (int t = 0; t < 20; t++) {
        all_alive();
        TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_check(&mon, counts));
    }
}

/* @verifies OBSW-SRS-193 */
void test_record_round_trip_and_cleared_on_take(void)
{
    volatile obsw_tmon_record_t r;
    obsw_tmon_record_set(&r, 3);
    TEST_ASSERT_EQUAL_UINT8(3, obsw_tmon_record_take(&r));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_record_take(&r));
}

/* @verifies OBSW-SRS-193 */
void test_record_rejects_garbage(void)
{
    volatile obsw_tmon_record_t r;

    r.magic   = 0xDEADBEEFUL; /* power-on contents */
    r.culprit = 2;
    r.check   = 0x12345678UL;
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_record_take(&r));

    obsw_tmon_record_set(&r, 2);
    r.culprit = 4; /* culprit changed, check word not */
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_record_take(&r));

    obsw_tmon_record_set(&r, OBSW_TMON_NONE);
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_record_take(&r));

    obsw_tmon_record_set(NULL, 1);
    TEST_ASSERT_EQUAL_UINT8(OBSW_TMON_NONE, obsw_tmon_record_take(NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_rejects_bad_args);
    RUN_TEST(test_healthy_tasks_never_reported);
    RUN_TEST(test_slow_task_within_deadline_not_reported);
    RUN_TEST(test_stuck_task_reported_at_its_deadline);
    RUN_TEST(test_slow_task_uses_its_own_longer_deadline);
    RUN_TEST(test_culprit_latched_even_if_task_recovers);
    RUN_TEST(test_counter_wrap_counts_as_alive);
    RUN_TEST(test_record_round_trip_and_cleared_on_take);
    RUN_TEST(test_record_rejects_garbage);
    return UNITY_END();
}
