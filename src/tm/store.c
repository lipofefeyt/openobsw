#include "obsw/tm/store.h"
#include "obsw/ccsds/space_packet.h"
#include <string.h>

#define SEQ_COUNT_MASK 0x3FFFU /* CCSDS packet sequence count: 14 bits */

int obsw_tm_store_init(obsw_tm_store_t *s)
{
    if (!s) {
        return OBSW_TM_ERR_NULL;
    }
    s->head     = 0;
    s->tail     = 0;
    s->lock     = NULL;
    s->unlock   = NULL;
    s->lock_ctx = NULL;
    s->seq_count = 0;
    return OBSW_TM_OK;
}

int obsw_tm_store_set_lock(obsw_tm_store_t *s, obsw_tm_store_lock_fn lock,
                           obsw_tm_store_lock_fn unlock, void *ctx)
{
    if (!s || ((lock == NULL) != (unlock == NULL))) {
        return OBSW_TM_ERR_NULL;
    }
    s->lock     = lock;
    s->unlock   = unlock;
    s->lock_ctx = ctx;
    return OBSW_TM_OK;
}

static void store_lock(const obsw_tm_store_t *s)
{
    if (s->lock != NULL) {
        s->lock(s->lock_ctx);
    }
}

static void store_unlock(const obsw_tm_store_t *s)
{
    if (s->unlock != NULL) {
        s->unlock(s->lock_ctx);
    }
}

static size_t next_slot(size_t idx)
{
    return (idx + 1U) & (OBSW_TM_STORE_SLOTS - 1U);
}

int obsw_tm_store_enqueue(obsw_tm_store_t *s, const uint8_t *pkt, uint16_t len)
{
    return obsw_tm_store_enqueue_parts(s, pkt, len, NULL, 0U);
}

int obsw_tm_store_enqueue_parts(obsw_tm_store_t *s,
                                const uint8_t *head,
                                uint16_t head_len,
                                const uint8_t *body,
                                uint16_t body_len)
{
    if (!s || !head || ((body_len > 0U) && !body)) {
        return OBSW_TM_ERR_NULL;
    }
    if ((head_len > OBSW_TM_MAX_PACKET_LEN) ||
        (body_len > (uint16_t)(OBSW_TM_MAX_PACKET_LEN - head_len))) {
        return OBSW_TM_ERR_TOO_LARGE;
    }
    uint16_t len = (uint16_t)(head_len + body_len);

    /* Several producers may share the store: the full check, the slot copy
     * and the head update must not interleave with another enqueue (#150). */
    int rc = OBSW_TM_OK;
    bool has_header = (len >= OBSW_SP_PRIMARY_HEADER_LEN);
    store_lock(s);
    uint16_t seq = s->seq_count;
    if (has_header) {
        /* Taken even when the store is full: the loss shows as a gap (#151) */
        s->seq_count = (uint16_t)((seq + 1U) & SEQ_COUNT_MASK);
    }
    if (next_slot(s->head) == s->tail) {
        rc = OBSW_TM_ERR_FULL;
    } else {
        uint8_t *d = s->slots[s->head].data;
        (void)memcpy(d, head, head_len);
        if (body_len > 0U) {
            (void)memcpy(d + head_len, body, body_len);
        }
        if (has_header) {
            /* Bytes 2-3: sequence flags (2 bits) and sequence count (14 bits) */
            d[2] = (uint8_t)((d[2] & 0xC0U) | ((uint8_t)(seq >> 8) & 0x3FU));
            d[3] = (uint8_t)(seq & 0xFFU);
        }
        s->slots[s->head].len = len;
        s->head = next_slot(s->head);
    }
    store_unlock(s);
    return rc;
}

int obsw_tm_store_dequeue(obsw_tm_store_t *s, uint8_t *buf,
                          size_t buf_len, uint16_t *out_len)
{
    if (!s || !buf || !out_len) {
        return OBSW_TM_ERR_NULL;
    }
    int rc = OBSW_TM_OK;
    store_lock(s);
    if (s->head == s->tail) {
        rc = OBSW_TM_ERR_EMPTY;
    } else {
        uint16_t len = s->slots[s->tail].len;
        if (buf_len < len) {
            rc = OBSW_TM_ERR_TOO_LARGE;
        } else {
            (void)memcpy(buf, s->slots[s->tail].data, len);
            *out_len = len;
            s->tail = next_slot(s->tail);
        }
    }
    store_unlock(s);
    return rc;
}

bool obsw_tm_store_empty(const obsw_tm_store_t *s)
{
    return s && (s->head == s->tail);
}

size_t obsw_tm_store_count(const obsw_tm_store_t *s)
{
    if (!s) {
        return 0;
    }
    return (s->head - s->tail) & (OBSW_TM_STORE_SLOTS - 1U);
}
