/**
 * @file store.h
 * @brief TM telemetry store — ring buffer for TM space packets.
 *
 * Store-and-forward buffer between telemetry sources and the downlink. Sized
 * at compile time; no dynamic allocation. Assigns the packet sequence count.
 */
#ifndef OBSW_TM_STORE_H
#define OBSW_TM_STORE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBSW_TM_OK              0
#define OBSW_TM_ERR_NULL       -1
#define OBSW_TM_ERR_FULL       -2
#define OBSW_TM_ERR_EMPTY      -3
#define OBSW_TM_ERR_TOO_LARGE  -4

/** Maximum TM packet size supported by the store (bytes). */
#ifndef OBSW_TM_MAX_PACKET_LEN
#define OBSW_TM_MAX_PACKET_LEN 1024U
#endif

/** Number of slots in the ring buffer. Must be a power of two. */
#ifndef OBSW_TM_STORE_SLOTS
#define OBSW_TM_STORE_SLOTS 32U
#endif

/**
 * Lock hook, called with the store's lock_ctx. A store shared by several
 * tasks gets a lock/unlock pair (obsw_tm_store_set_lock); enqueue and
 * dequeue then run between them. The pair must nest: producers can already
 * hold it (FreeRTOS: taskENTER_CRITICAL/taskEXIT_CRITICAL, not a mutex).
 */
typedef void (*obsw_tm_store_lock_fn)(void *ctx);

/** One slot in the ring buffer. */
typedef struct {
    uint8_t  data[OBSW_TM_MAX_PACKET_LEN];
    uint16_t len;
} obsw_tm_slot_t;

/** TM store — embed in application state, initialise with obsw_tm_store_init. */
typedef struct {
    obsw_tm_slot_t slots[OBSW_TM_STORE_SLOTS];
    volatile size_t head;   /**< Next slot to write */
    volatile size_t tail;   /**< Next slot to read  */
    obsw_tm_store_lock_fn lock;    /**< NULL: no lock (single-threaded use) */
    obsw_tm_store_lock_fn unlock;  /**< NULL: no lock */
    void                 *lock_ctx;
    uint16_t              seq_count; /**< Next CCSDS packet sequence count (14 bits) */
} obsw_tm_store_t;

/** Initialise store to empty state, with no lock. */
int obsw_tm_store_init(obsw_tm_store_t *s);

/**
 * Make enqueue and dequeue run between lock(ctx) and unlock(ctx).
 * Call after obsw_tm_store_init, before the store is shared. Pass NULL for
 * both to remove the lock.
 * @return OBSW_TM_OK, or OBSW_TM_ERR_NULL if s is NULL or only one of
 *         lock and unlock is given.
 */
int obsw_tm_store_set_lock(obsw_tm_store_t *s, obsw_tm_store_lock_fn lock,
                           obsw_tm_store_lock_fn unlock, void *ctx);

/**
 * Enqueue a TM packet.
 *
 * The store owns the CCSDS packet sequence count (#151): it writes its next
 * count into the stored copy of every packet that has a full primary header
 * (6 bytes or more), keeping the sequence flags, and advances the count
 * modulo 2^14. Counts follow the order packets enter the store, which is the
 * downlink order, and are taken under the store's lock, so producers in
 * several tasks never repeat one. A packet the store has no room for still
 * takes a count, so ground sees the lost packet as a gap. The count is per
 * store; a mission that sends several APIDs needs one store per APID.
 *
 * @param s    Initialised store.
 * @param pkt  Packet bytes to copy in.
 * @param len  Packet length (must be <= OBSW_TM_MAX_PACKET_LEN).
 * @return OBSW_TM_OK, OBSW_TM_ERR_FULL, or OBSW_TM_ERR_TOO_LARGE.
 */
int obsw_tm_store_enqueue(obsw_tm_store_t *s,
                           const uint8_t *pkt, uint16_t len);

/**
 * Enqueue a TM packet given as two pieces: @p head then @p body.
 *
 * Same as obsw_tm_store_enqueue() on the concatenation, including the
 * sequence count, but the pieces are copied straight into the slot, so the
 * caller needs no packet-sized buffer of its own (#170). obsw_pus_tm_build()
 * passes its headers as @p head and the application data as @p body.
 *
 * @param s         Initialised store.
 * @param head      First bytes of the packet (normally the headers).
 * @param head_len  Length of @p head.
 * @param body      Rest of the packet; may be NULL when @p body_len is 0.
 * @param body_len  Length of @p body.
 * @return OBSW_TM_OK, OBSW_TM_ERR_NULL, OBSW_TM_ERR_FULL, or
 *         OBSW_TM_ERR_TOO_LARGE (@p head_len + @p body_len over
 *         OBSW_TM_MAX_PACKET_LEN).
 */
int obsw_tm_store_enqueue_parts(obsw_tm_store_t *s,
                                const uint8_t *head,
                                uint16_t head_len,
                                const uint8_t *body,
                                uint16_t body_len);

/**
 * Dequeue the oldest TM packet.
 *
 * @param s        Initialised store.
 * @param buf      Caller-provided buffer to copy into.
 * @param buf_len  Size of buf.
 * @param out_len  Set to actual packet length on success.
 * @return OBSW_TM_OK, OBSW_TM_ERR_EMPTY, or OBSW_TM_ERR_TOO_LARGE.
 */
int obsw_tm_store_dequeue(obsw_tm_store_t *s,
                           uint8_t *buf, size_t buf_len,
                           uint16_t *out_len);

/** True if the store contains no packets. Not locked: a snapshot. */
bool obsw_tm_store_empty(const obsw_tm_store_t *s);

/** Number of packets currently held in the store. Not locked: a snapshot. */
size_t obsw_tm_store_count(const obsw_tm_store_t *s);

#ifdef __cplusplus
}
#endif

#endif /* OBSW_TM_STORE_H */
