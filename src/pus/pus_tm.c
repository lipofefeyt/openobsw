/**
 * @file pus_tm.c
 * @brief PUS-C TM packet builder.
 *
 * Assembles a PUS-C TM space packet (primary header + secondary header +
 * application data) and enqueues it into the TM store. All PUS services
 * route their telemetry through this single entry point.
 */
#include "obsw/pus/pus_tm.h"
#include "obsw/ccsds/space_packet.h"

int obsw_pus_tm_build(obsw_tm_store_t *store,
                      uint16_t apid,
                      uint8_t svc,
                      uint8_t subsvc,
                      uint16_t msg_counter,
                      uint16_t dest_id,
                      uint32_t timestamp,
                      const uint8_t *data,
                      uint16_t data_len)
{
    if (!store) {
        return OBSW_PUS_TM_ERR_NULL;
    }
    if ((data_len > 0U) && !data) {
        return OBSW_PUS_TM_ERR_NULL;
    }

    /* Total payload = PUS secondary header + application data */
    uint16_t payload_len = (uint16_t)(OBSW_PUS_TM_SEC_HDR_LEN + data_len);
    /* data_len field in primary header = total octets in data field - 1 */
    uint16_t pkt_data_len = (uint16_t)(payload_len - 1U);

    uint16_t total = (uint16_t)(OBSW_SP_PRIMARY_HEADER_LEN + payload_len);
    if (total > OBSW_TM_MAX_PACKET_LEN) {
        return OBSW_PUS_TM_ERR_TOO_LARGE;
    }

    /* Headers only: the store copies them and the application data straight
     * into its slot, so no packet-sized buffer sits on the caller's task
     * stack (#170). */
    uint8_t buf[OBSW_SP_PRIMARY_HEADER_LEN + OBSW_PUS_TM_SEC_HDR_LEN];

    /* ---- Primary header ---- */
    obsw_sp_primary_hdr_t hdr = {
        .version = 0,
        .type = OBSW_SP_TYPE_TM,
        .sec_hdr_flag = 1,
        .apid = apid,
        .seq_flags = OBSW_SP_SEQ_UNSEGMENTED,
        .seq_count = 0, /* assigned by the TM store (obsw_tm_store_enqueue) */
        .data_len = pkt_data_len,
    };
    (void)obsw_sp_encode_primary(&hdr, buf);

    /* ---- PUS-C TM secondary header ---- */
    uint8_t *p = buf + OBSW_SP_PRIMARY_HEADER_LEN;
    p[0]  = OBSW_PUS_VERSION;
    p[1]  = svc;
    p[2]  = subsvc;
    p[3]  = (uint8_t)(msg_counter >> 8);
    p[4]  = (uint8_t)(msg_counter & 0xFFU);
    p[5]  = (uint8_t)(dest_id >> 8);
    p[6]  = (uint8_t)(dest_id & 0xFFU);
    p[7]  = (uint8_t)(timestamp >> 24);
    p[8]  = (uint8_t)(timestamp >> 16);
    p[9]  = (uint8_t)(timestamp >> 8);
    p[10] = (uint8_t)(timestamp & 0xFFU);

    int rc = obsw_tm_store_enqueue_parts(store, buf, (uint16_t)sizeof(buf), data, data_len);
    return (rc == OBSW_TM_OK) ? OBSW_PUS_TM_OK : OBSW_PUS_TM_ERR_STORE;
}
