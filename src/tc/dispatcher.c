/**
 * @file dispatcher.c
 * @brief TC command dispatcher — routes incoming TC packets to handlers.
 *
 * Parses the space packet primary and PUS secondary headers, checks the
 * packet error control field, applies the optional acceptance gate, then
 * performs a linear scan of the routing table for a matching (APID,
 * service, subservice) tuple. Wildcard APID (0xFFFF) matches any source.
 */
#include "obsw/tc/dispatcher.h"
#include "obsw/ccsds/tc_frame.h"
#include <string.h>

/* PUS-C secondary header layout (TC): CRC excluded here, minimal fields */
#define PUS_TC_SEC_HDR_LEN 5U  /* PUS-C: ver+ack(1) + svc(1) + subsvc(1) + src_id(2) */
#define PUS_TC_PEC_LEN     2U  /* packet error control: CRC-16/CCITT, big-endian */

/* True if the last two bytes of the data field hold the CRC of everything
 * before them (#173). Caller guarantees payload_len >= PUS_TC_PEC_LEN. */
static bool pec_ok(const uint8_t *pkt, const obsw_sp_packet_t *sp)
{
    size_t covered = OBSW_SP_PRIMARY_HEADER_LEN + sp->payload_len - PUS_TC_PEC_LEN;
    uint16_t received = (uint16_t)(((uint16_t)pkt[covered] << 8) | pkt[covered + 1U]);
    return obsw_crc16_ccitt(pkt, covered) == received;
}

int obsw_tc_dispatcher_init(obsw_tc_dispatcher_t *d,
                            obsw_tc_route_t *table,
                            size_t table_len,
                            obsw_tc_responder_t responder,
                            void *responder_ctx)
{
    if (!d || !table || !responder)
    {
        return OBSW_TC_ERR_NULL;
    }

    d->table = table;
    d->table_len = table_len;
    d->responder = responder;
    d->responder_ctx = responder_ctx;
    d->gate = NULL;
    d->gate_ctx = NULL;

    return OBSW_TC_OK;
}

int obsw_tc_packet_check(const uint8_t *pkt, size_t len, uint8_t *service)
{
    if (pkt == NULL) {
        return OBSW_TC_ERR_NULL;
    }
    obsw_sp_packet_t sp;
    if ((obsw_sp_parse(pkt, len, &sp) != OBSW_SP_OK) || (sp.hdr.type != OBSW_SP_TYPE_TC) ||
        (sp.hdr.sec_hdr_flag == 0U) || (sp.payload_len < (PUS_TC_SEC_HDR_LEN + PUS_TC_PEC_LEN))) {
        return OBSW_TC_ERR_PARSE;
    }
    if (!pec_ok(pkt, &sp)) {
        return OBSW_TC_ERR_CRC;
    }
    if (service != NULL) {
        *service = sp.payload[1];
    }
    return OBSW_TC_OK;
}

int obsw_tc_dispatcher_set_gate(obsw_tc_dispatcher_t *d,
                                obsw_tc_gate_t gate,
                                void *gate_ctx)
{
    if (!d)
    {
        return OBSW_TC_ERR_NULL;
    }

    d->gate = gate;
    d->gate_ctx = gate_ctx;

    return OBSW_TC_OK;
}

int obsw_tc_dispatcher_feed(obsw_tc_dispatcher_t *d,
                            const uint8_t *frame,
                            size_t frame_len)
{
    if (!d || !frame)
    {
        return OBSW_TC_ERR_NULL;
    }

    /* Parse primary header */
    obsw_sp_packet_t pkt;
    if (obsw_sp_parse(frame, frame_len, &pkt) != OBSW_SP_OK)
    {
        return OBSW_TC_ERR_PARSE;
    }

    /* Extract PUS secondary header fields */
    if (!pkt.hdr.sec_hdr_flag || (pkt.payload_len < (PUS_TC_SEC_HDR_LEN + PUS_TC_PEC_LEN)))
    {
        return OBSW_TC_ERR_PARSE;
    }

    obsw_tc_t tc;
    tc.apid = pkt.hdr.apid;
    tc.seq_count = pkt.hdr.seq_count;
    tc.service = pkt.payload[1]; /* byte 0: PUS ver+ack, byte 1: svc */
    tc.subservice = pkt.payload[2];
    /* source ID in bytes 3-4, skip for now */
    uint16_t ud_len = (uint16_t)(pkt.payload_len - PUS_TC_SEC_HDR_LEN - PUS_TC_PEC_LEN);
    tc.user_data = (ud_len > 0U) ? (pkt.payload + PUS_TC_SEC_HDR_LEN) : NULL;
    tc.user_data_len = ud_len;

    /* A corrupted TC never reaches the gate or a handler */
    if (!pec_ok(frame, &pkt))
    {
        d->responder(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_CRC, &tc, d->responder_ctx);
        return OBSW_TC_ERR_CRC;
    }

    if (d->gate && !d->gate(&tc, d->gate_ctx))
    {
        d->responder(OBSW_TC_ACK_REJECT | OBSW_TC_REJECT_GATED, &tc, d->responder_ctx);
        return OBSW_TC_ERR_GATED;
    }

    /* Route lookup — first match wins */
    uint8_t reason = OBSW_TC_REJECT_SVC;
    for (size_t i = 0; i < d->table_len; i++)
    {
        const obsw_tc_route_t *r = &d->table[i];
        if (((r->apid != 0xFFFFU) && (r->apid != tc.apid)) || (r->service != tc.service))
        {
            continue;
        }
        if (r->subservice == tc.subservice)
        {
            int rc = r->handler(&tc, d->responder, r->ctx);
            return (rc == 0) ? OBSW_TC_OK : OBSW_TC_ERR_HANDLER;
        }
        reason = OBSW_TC_REJECT_SUBSVC;
    }

    /* No route — send reject */
    d->responder(OBSW_TC_ACK_REJECT | reason, &tc, d->responder_ctx);
    return OBSW_TC_ERR_NO_ROUTE;
}
