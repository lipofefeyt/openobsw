#include "unity.h"
#include "obsw/tc/dispatcher.h"
#include "obsw/ccsds/space_packet.h"
#include "obsw/ccsds/tc_frame.h"
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* ------------------------------------------------------------------ */
/* Test infrastructure                                                 */
/* ------------------------------------------------------------------ */

static uint8_t last_ack_flags;
static uint16_t last_ack_apid;
static int handler_call_count;
static uint16_t handler_seen_ud_len;
static uint8_t handler_seen_ud0;

static void test_responder(uint8_t flags, const obsw_tc_t *tc, void *ctx)
{
    (void)ctx;
    last_ack_flags = flags;
    last_ack_apid = tc->apid;
}

static int noop_handler(const obsw_tc_t *tc,
                        obsw_tc_responder_t respond,
                        void *ctx)
{
    (void)ctx;
    handler_call_count++;
    handler_seen_ud_len = tc->user_data_len;
    handler_seen_ud0    = (tc->user_data != NULL) ? tc->user_data[0] : 0U;
    respond(OBSW_TC_ACK_ACCEPT | OBSW_TC_ACK_COMPLETE, tc, NULL);
    return 0;
}

static int failing_handler(const obsw_tc_t *tc,
                           obsw_tc_responder_t respond,
                           void *ctx)
{
    (void)tc;
    (void)respond;
    (void)ctx;
    return -1;
}

/* Build a PUS-C TC packet for svc/subsvc on apid with app_len bytes of
 * application data, ending in its CRC-16/CCITT packet error control */
static size_t make_tc_app(uint8_t *buf, uint16_t apid, uint8_t svc, uint8_t subsvc,
                          const uint8_t *app, uint8_t app_len)
{
    obsw_sp_primary_hdr_t hdr = {
        .type = OBSW_SP_TYPE_TC,
        .sec_hdr_flag = 1,
        .apid = apid,
        .seq_flags = OBSW_SP_SEQ_UNSEGMENTED,
        .seq_count = 1,
        .data_len = (uint16_t)(6U + app_len), /* 5 sec hdr + app + 2 CRC - 1 */
    };
    obsw_sp_encode_primary(&hdr, buf);
    buf[6] = 0x11; /* PUS-C version + ack flags */
    buf[7] = svc;
    buf[8] = subsvc;
    buf[9] = 0x00;
    buf[10] = 0x00; /* src_id LSB */
    if (app_len > 0U) {
        memcpy(buf + 11, app, app_len);
    }
    size_t n = 11U + app_len;
    uint16_t crc = obsw_crc16_ccitt(buf, n);
    buf[n] = (uint8_t)(crc >> 8);
    buf[n + 1U] = (uint8_t)(crc & 0xFFU);
    return n + 2U;
}

/* Build a minimal PUS-C TC packet (no application data) */
static size_t make_tc_frame(uint8_t *buf, size_t buf_len,
                            uint16_t apid, uint8_t svc, uint8_t subsvc)
{
    (void)buf_len;
    return make_tc_app(buf, apid, svc, subsvc, NULL, 0);
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

/* @verifies OBSW-SRS-060 */
void test_init_null_args(void)
{
    obsw_tc_dispatcher_t d;
    obsw_tc_route_t table[1];
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NULL,
                          obsw_tc_dispatcher_init(NULL, table, 1, test_responder, NULL));
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NULL,
                          obsw_tc_dispatcher_init(&d, NULL, 1, test_responder, NULL));
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NULL,
                          obsw_tc_dispatcher_init(&d, table, 1, NULL, NULL));
}

/* @verifies OBSW-SRS-060 */
void test_dispatch_matching_route(void)
{
    handler_call_count = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0x010, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_ACCEPT | OBSW_TC_ACK_COMPLETE,
                            last_ack_flags);
}

/* @verifies OBSW-SRS-061 */
void test_dispatch_no_route(void)
{
    obsw_tc_route_t table[] = {
        {.apid = 0x010, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    /* send svc 3 — not in table */
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 3, 25);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NO_ROUTE,
                          obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_SVC, last_ack_flags);
}

/* @verifies OBSW-SRS-061 */
void test_dispatch_no_route_known_service(void)
{
    obsw_tc_route_t table[] = {
        {.apid = 0x010, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 9);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NO_ROUTE, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_SUBSVC, last_ack_flags);
}

/* @verifies OBSW-SRS-061 */
void test_dispatch_service_on_other_apid_is_illegal_svc(void)
{
    obsw_tc_route_t table[] = {
        {.apid = 0x020, .service = 17, .subservice = 2, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NO_ROUTE, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_SVC, last_ack_flags);
}

/* Gate that only lets service 17 through and records what it saw */
static int gate_call_count;
static uint8_t gate_seen_svc;

static bool svc17_gate(const obsw_tc_t *tc, void *ctx)
{
    (void)ctx;
    gate_call_count++;
    gate_seen_svc = tc->service;
    return tc->service == 17;
}

/* @verifies OBSW-SRS-062 */
void test_gate_rejects_before_handler(void)
{
    handler_call_count = 0;
    gate_call_count    = 0;
    last_ack_flags     = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 8, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);
    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_set_gate(&d, svc17_gate, NULL));

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 8, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_GATED, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(0, handler_call_count);
    TEST_ASSERT_EQUAL_INT(1, gate_call_count);
    TEST_ASSERT_EQUAL_UINT8(8, gate_seen_svc);
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_GATED, last_ack_flags);
}

/* @verifies OBSW-SRS-062 */
void test_gate_allows_then_routes(void)
{
    handler_call_count = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);
    obsw_tc_dispatcher_set_gate(&d, svc17_gate, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
}

/* @verifies OBSW-SRS-062 */
void test_gate_cleared_with_null(void)
{
    handler_call_count = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 8, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);
    obsw_tc_dispatcher_set_gate(&d, svc17_gate, NULL);
    obsw_tc_dispatcher_set_gate(&d, NULL, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 8, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
}

/* @verifies OBSW-SRS-062 */
void test_set_gate_null_dispatcher(void)
{
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_NULL, obsw_tc_dispatcher_set_gate(NULL, svc17_gate, NULL));
}

/* @verifies OBSW-SRS-064 */
void test_unparseable_packet_dropped_without_response(void)
{
    handler_call_count = 0;
    last_ack_flags     = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);

    /* Truncated below the primary header's declared length */
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_PARSE, obsw_tc_dispatcher_feed(&d, frame, len - 1));
    /* No PUS secondary header */
    frame[0] &= (uint8_t)~0x08U;
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_PARSE, obsw_tc_dispatcher_feed(&d, frame, len));

    TEST_ASSERT_EQUAL_INT(0, handler_call_count);
    TEST_ASSERT_EQUAL_UINT8(0, last_ack_flags);
}

/* @verifies OBSW-SRS-060 */
void test_dispatch_wildcard_apid(void)
{
    handler_call_count = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x7FF, 17, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
}

/* @verifies OBSW-SRS-060 */
void test_dispatch_handler_error(void)
{
    obsw_tc_route_t table[] = {
        {.apid = 0x010, .service = 5, .subservice = 1, .handler = failing_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 5, 1);

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_HANDLER,
                          obsw_tc_dispatcher_feed(&d, frame, len));
}

/* @verifies OBSW-SRS-060 */
void test_dispatch_first_match_wins(void)
{
    handler_call_count = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0x010, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
        {.apid = 0x010, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 2, test_responder, NULL);

    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);

    obsw_tc_dispatcher_feed(&d, frame, len);
    /* Only the first entry should fire */
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
}

/* @verifies OBSW-SRS-066 */
void test_crc_excluded_from_user_data(void)
{
    handler_call_count  = 0;
    handler_seen_ud_len = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 8, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    const uint8_t app[3] = {0x00, 0x01, 0x00};
    uint8_t frame[24];
    size_t len = make_tc_app(frame, 0x010, 8, 1, app, sizeof(app));

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
    TEST_ASSERT_EQUAL_UINT16(3, handler_seen_ud_len);
}

/* @verifies OBSW-SRS-066 */
void test_bad_crc_rejected_before_gate_and_handler(void)
{
    handler_call_count = 0;
    gate_call_count    = 0;
    last_ack_flags     = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);
    obsw_tc_dispatcher_set_gate(&d, svc17_gate, NULL);

    const uint8_t app[2] = {0x12, 0x34};
    uint8_t frame[24];
    size_t len = make_tc_app(frame, 0x010, 17, 1, app, sizeof(app));
    frame[11] ^= 0x01U; /* one flipped bit in the application data */

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_CRC, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(0, handler_call_count);
    TEST_ASSERT_EQUAL_INT(0, gate_call_count);
    TEST_ASSERT_EQUAL_UINT8(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_CRC, last_ack_flags);
    TEST_ASSERT_EQUAL_UINT16(0x010, last_ack_apid);

    /* A flipped CRC bit is rejected the same way */
    frame[11] ^= 0x01U;
    frame[len - 1U] ^= 0x80U;
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_CRC, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(0, handler_call_count);

    /* Restored, it runs */
    frame[len - 1U] ^= 0x80U;
    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_dispatcher_feed(&d, frame, len));
    TEST_ASSERT_EQUAL_INT(1, handler_call_count);
    TEST_ASSERT_EQUAL_UINT8(0x12, handler_seen_ud0);
}

/* @verifies OBSW-SRS-064, OBSW-SRS-066 */
void test_packet_without_room_for_crc_dropped(void)
{
    handler_call_count = 0;
    last_ack_flags     = 0;

    obsw_tc_route_t table[] = {
        {.apid = 0xFFFF, .service = 17, .subservice = 1, .handler = noop_handler, .ctx = NULL},
    };
    obsw_tc_dispatcher_t d;
    obsw_tc_dispatcher_init(&d, table, 1, test_responder, NULL);

    /* Secondary header only, no packet error control (pre-#173 layout) */
    uint8_t frame[16];
    obsw_sp_primary_hdr_t hdr = {.type = OBSW_SP_TYPE_TC, .sec_hdr_flag = 1, .apid = 0x010,
                                 .seq_flags = OBSW_SP_SEQ_UNSEGMENTED, .seq_count = 1,
                                 .data_len = 4};
    obsw_sp_encode_primary(&hdr, frame);
    frame[6] = 0x11;
    frame[7] = 17;
    frame[8] = 1;
    frame[9] = 0;
    frame[10] = 0;

    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_PARSE, obsw_tc_dispatcher_feed(&d, frame, 11));
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_PARSE, obsw_tc_packet_check(frame, 11, NULL));
    TEST_ASSERT_EQUAL_INT(0, handler_call_count);
    TEST_ASSERT_EQUAL_UINT8(0, last_ack_flags);
}

/* @verifies OBSW-SRS-066 */
void test_packet_check_verifies_crc(void)
{
    uint8_t frame[16];
    size_t len = make_tc_frame(frame, sizeof(frame), 0x010, 17, 1);
    uint8_t svc = 0;

    TEST_ASSERT_EQUAL_INT(OBSW_TC_OK, obsw_tc_packet_check(frame, len, &svc));
    TEST_ASSERT_EQUAL_UINT8(17, svc);
    frame[8] ^= 0x04U;
    TEST_ASSERT_EQUAL_INT(OBSW_TC_ERR_CRC, obsw_tc_packet_check(frame, len, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_null_args);
    RUN_TEST(test_dispatch_matching_route);
    RUN_TEST(test_dispatch_no_route);
    RUN_TEST(test_dispatch_no_route_known_service);
    RUN_TEST(test_dispatch_service_on_other_apid_is_illegal_svc);
    RUN_TEST(test_gate_rejects_before_handler);
    RUN_TEST(test_gate_allows_then_routes);
    RUN_TEST(test_gate_cleared_with_null);
    RUN_TEST(test_set_gate_null_dispatcher);
    RUN_TEST(test_dispatch_wildcard_apid);
    RUN_TEST(test_unparseable_packet_dropped_without_response);
    RUN_TEST(test_dispatch_handler_error);
    RUN_TEST(test_dispatch_first_match_wins);
    RUN_TEST(test_crc_excluded_from_user_data);
    RUN_TEST(test_bad_crc_rejected_before_gate_and_handler);
    RUN_TEST(test_packet_without_room_for_crc_dropped);
    RUN_TEST(test_packet_check_verifies_crc);
    return UNITY_END();
}
