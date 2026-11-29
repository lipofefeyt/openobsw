#include "unity.h"
#include "obsw/tm/store.h"
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* @verifies OBSW-SRS-050 */
void test_init_empty(void)
{
    obsw_tm_store_t s;
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_init(&s));
    TEST_ASSERT_TRUE(obsw_tm_store_empty(&s));
    TEST_ASSERT_EQUAL_size_t(0, obsw_tm_store_count(&s));
}

/* @verifies OBSW-SRS-050 */
void test_enqueue_dequeue(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t pkt[] = {0xDE, 0xAD, 0xBE, 0xEF};
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                          obsw_tm_store_enqueue(&s, pkt, sizeof(pkt)));
    TEST_ASSERT_EQUAL_size_t(1, obsw_tm_store_count(&s));

    uint8_t out[8];
    uint16_t len = 0;
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                          obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
    TEST_ASSERT_EQUAL_UINT16(4, len);
    TEST_ASSERT_EQUAL_MEMORY(pkt, out, 4);
    TEST_ASSERT_TRUE(obsw_tm_store_empty(&s));
}

/* @verifies OBSW-SRS-050 */
void test_fifo_order(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t pkt1[] = {0x01};
    uint8_t pkt2[] = {0x02};
    obsw_tm_store_enqueue(&s, pkt1, 1);
    obsw_tm_store_enqueue(&s, pkt2, 1);

    uint8_t out[4];
    uint16_t len;
    obsw_tm_store_dequeue(&s, out, sizeof(out), &len);
    TEST_ASSERT_EQUAL_UINT8(0x01, out[0]);

    obsw_tm_store_dequeue(&s, out, sizeof(out), &len);
    TEST_ASSERT_EQUAL_UINT8(0x02, out[0]);
}

/* @verifies OBSW-SRS-050 */
void test_dequeue_empty(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t out[4];
    uint16_t len;
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_EMPTY,
                          obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
}

/* @verifies OBSW-SRS-051 */
void test_packet_too_large(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t big[OBSW_TM_MAX_PACKET_LEN + 1];
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_TOO_LARGE,
                          obsw_tm_store_enqueue(&s, big, sizeof(big)));
}

/* @verifies OBSW-SRS-051 */
void test_store_full(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t pkt[] = {0xAA};
    int rc = OBSW_TM_OK;
    /* Ring buffer holds SLOTS-1 packets */
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1; i++)
        rc = obsw_tm_store_enqueue(&s, pkt, 1);
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, rc);

    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_FULL,
                          obsw_tm_store_enqueue(&s, pkt, 1));
}

/* @verifies OBSW-SRS-050 */
void test_ring_buffer_wraparound(void)
{
    obsw_tm_store_t s;
    obsw_tm_store_init(&s);

    uint8_t pkt[2];
    uint8_t out[4];
    uint16_t len;

    /* Fill to capacity, drain — advances head and tail to SLOTS-1 */
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1; i++) {
        pkt[0] = (uint8_t)(i & 0xFFU);
        pkt[1] = (uint8_t)(i >> 8);
        TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                              obsw_tm_store_enqueue(&s, pkt, 2));
    }
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1; i++) {
        TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                              obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
        TEST_ASSERT_EQUAL_UINT16(2, len);
        TEST_ASSERT_EQUAL_UINT8((uint8_t)(i & 0xFFU), out[0]);
    }
    TEST_ASSERT_TRUE(obsw_tm_store_empty(&s));

    /* Second fill: head/tail have wrapped. Verify FIFO order is preserved. */
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1; i++) {
        pkt[0] = (uint8_t)((i + 1U) & 0xFFU);
        TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                              obsw_tm_store_enqueue(&s, pkt, 1));
    }
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1; i++) {
        TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                              obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)((i + 1U) & 0xFFU), out[0]);
    }
    TEST_ASSERT_TRUE(obsw_tm_store_empty(&s));
}

/* ------------------------------------------------------------------ */
/* Lock hooks (#150)                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    int depth;      /* current nesting */
    int locks;      /* lock calls */
    int unlocks;    /* unlock calls */
} lock_probe_t;

static void probe_lock(void *ctx)
{
    lock_probe_t *p = (lock_probe_t *)ctx;
    p->depth++;
    p->locks++;
}

static void probe_unlock(void *ctx)
{
    lock_probe_t *p = (lock_probe_t *)ctx;
    TEST_ASSERT_TRUE_MESSAGE(p->depth > 0, "unlock without lock");
    p->depth--;
    p->unlocks++;
}

/* @verifies OBSW-SRS-052 */
void test_lock_set_rejects_half_pair(void)
{
    obsw_tm_store_t s;
    lock_probe_t p = {0};
    obsw_tm_store_init(&s);
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_NULL,
                          obsw_tm_store_set_lock(&s, probe_lock, NULL, &p));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_NULL,
                          obsw_tm_store_set_lock(&s, NULL, probe_unlock, &p));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_NULL,
                          obsw_tm_store_set_lock(NULL, probe_lock, probe_unlock, &p));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK,
                          obsw_tm_store_set_lock(&s, probe_lock, probe_unlock, &p));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_set_lock(&s, NULL, NULL, NULL));
}

/* @verifies OBSW-SRS-052 */
void test_lock_balanced_on_every_path(void)
{
    obsw_tm_store_t s;
    lock_probe_t p = {0};
    uint8_t pkt[4] = {1, 2, 3, 4};
    uint8_t out[OBSW_TM_MAX_PACKET_LEN];
    uint8_t small[2];
    uint16_t len = 0;

    obsw_tm_store_init(&s);
    obsw_tm_store_set_lock(&s, probe_lock, probe_unlock, &p);

    /* dequeue, empty */
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_EMPTY, obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
    /* enqueue, ok */
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_enqueue(&s, pkt, sizeof(pkt)));
    /* dequeue, buffer too small */
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_TOO_LARGE,
                          obsw_tm_store_dequeue(&s, small, sizeof(small), &len));
    /* dequeue, ok */
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
    TEST_ASSERT_EQUAL_UINT16(sizeof(pkt), len);
    TEST_ASSERT_EQUAL_INT(4, p.locks);

    /* enqueue, full */
    for (size_t i = 0; i < OBSW_TM_STORE_SLOTS - 1U; i++)
        TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_enqueue(&s, pkt, 1));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_FULL, obsw_tm_store_enqueue(&s, pkt, 1));
    TEST_ASSERT_EQUAL_INT(4 + (int)OBSW_TM_STORE_SLOTS, p.locks);

    /* argument errors are rejected before the lock is taken */
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_TOO_LARGE,
                          obsw_tm_store_enqueue(&s, pkt, OBSW_TM_MAX_PACKET_LEN + 1U));
    TEST_ASSERT_EQUAL_INT(OBSW_TM_ERR_NULL, obsw_tm_store_enqueue(&s, NULL, 1));
    TEST_ASSERT_EQUAL_INT(4 + (int)OBSW_TM_STORE_SLOTS, p.locks);

    TEST_ASSERT_EQUAL_INT(p.locks, p.unlocks);
    TEST_ASSERT_EQUAL_INT(0, p.depth);
}

/* A producer that already holds the lock (as a FreeRTOS task inside
 * taskENTER_CRITICAL does) can enqueue: the hooks nest. */
/* @verifies OBSW-SRS-052 */
void test_lock_nests_inside_caller_lock(void)
{
    obsw_tm_store_t s;
    lock_probe_t p = {0};
    uint8_t pkt[1] = {7};
    uint8_t out[4];
    uint16_t len = 0;

    obsw_tm_store_init(&s);
    obsw_tm_store_set_lock(&s, probe_lock, probe_unlock, &p);
    probe_lock(&p);
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_enqueue(&s, pkt, 1));
    TEST_ASSERT_EQUAL_INT(1, p.depth);
    probe_unlock(&p);
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_dequeue(&s, out, sizeof(out), &len));
    TEST_ASSERT_EQUAL_UINT8(7, out[0]);
    TEST_ASSERT_EQUAL_INT(0, p.depth);
}

/* init clears a lock left from earlier use. */
/* @verifies OBSW-SRS-052 */
void test_init_clears_lock(void)
{
    obsw_tm_store_t s;
    lock_probe_t p = {0};
    uint8_t pkt[1] = {1};

    obsw_tm_store_init(&s);
    obsw_tm_store_set_lock(&s, probe_lock, probe_unlock, &p);
    obsw_tm_store_init(&s);
    TEST_ASSERT_EQUAL_INT(OBSW_TM_OK, obsw_tm_store_enqueue(&s, pkt, 1));
    TEST_ASSERT_EQUAL_INT(0, p.locks);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_empty);
    RUN_TEST(test_enqueue_dequeue);
    RUN_TEST(test_fifo_order);
    RUN_TEST(test_dequeue_empty);
    RUN_TEST(test_packet_too_large);
    RUN_TEST(test_store_full);
    RUN_TEST(test_ring_buffer_wraparound);
    RUN_TEST(test_lock_set_rejects_half_pair);
    RUN_TEST(test_lock_balanced_on_every_path);
    RUN_TEST(test_lock_nests_inside_caller_lock);
    RUN_TEST(test_init_clears_lock);
    return UNITY_END();
}
