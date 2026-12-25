/**
 * @file dispatcher.h
 * @brief TC command dispatcher — routes incoming TC packets to handlers.
 *
 * Design principles:
 *  - Zero dynamic allocation; routing table is caller-owned static memory.
 *  - Handlers are decoupled from transport via the responder callback.
 *  - Each handler carries its own context pointer — no global state.
 */
#ifndef OBSW_TC_DISPATCHER_H
#define OBSW_TC_DISPATCHER_H

#include "obsw/ccsds/space_packet.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Return codes                                                        */
/* ------------------------------------------------------------------ */

#define OBSW_TC_OK               0
#define OBSW_TC_ERR_NULL        -1
#define OBSW_TC_ERR_NO_ROUTE    -2   /**< No handler matched          */
#define OBSW_TC_ERR_HANDLER     -3   /**< Handler returned an error   */
#define OBSW_TC_ERR_PARSE       -4   /**< Packet could not be parsed  */
#define OBSW_TC_ERR_GATED       -5   /**< Refused by the dispatcher gate */
#define OBSW_TC_ERR_CRC         -6   /**< Packet error control mismatch */

/* ------------------------------------------------------------------ */
/* TC packet descriptor                                               */
/* ------------------------------------------------------------------ */

/**
 * A fully parsed TC command passed to handlers.
 * All pointers reference the caller's packet buffer (zero copy).
 */
typedef struct {
    uint16_t        apid;
    uint8_t         service;
    uint8_t         subservice;
    uint16_t        seq_count;
    const uint8_t  *user_data;     /**< PUS user data field (may be NULL) */
    uint16_t        user_data_len; /**< Excludes the packet error control */
} obsw_tc_t;

/* ------------------------------------------------------------------ */
/* Responder callback                                                  */
/* ------------------------------------------------------------------ */

/** Acknowledgement flags (PUS-C S1 style) */
#define OBSW_TC_ACK_ACCEPT   0x01U
#define OBSW_TC_ACK_START    0x02U
#define OBSW_TC_ACK_PROGRESS 0x04U
#define OBSW_TC_ACK_COMPLETE 0x08U
#define OBSW_TC_ACK_REJECT   0x80U   /**< Negative ack */

/** Rejection reasons, set together with OBSW_TC_ACK_REJECT by the dispatcher.
 *  A value of the OBSW_TC_REJECT_MASK field, not independent bits. */
#define OBSW_TC_REJECT_MASK   0x70U
#define OBSW_TC_REJECT_SVC    0x10U   /**< No route for this service      */
#define OBSW_TC_REJECT_SUBSVC 0x20U   /**< Service routed, subservice not */
#define OBSW_TC_REJECT_CRC    0x30U   /**< Packet error control mismatch  */
#define OBSW_TC_REJECT_GATED  0x40U   /**< Refused by the gate (e.g. mode) */

/**
 * Called by a handler to emit a TM acknowledgement.
 *
 * @param flags   Combination of OBSW_TC_ACK_* flags.
 * @param tc      The originating TC command.
 * @param ctx     Opaque context provided at dispatcher init.
 */
typedef void (*obsw_tc_responder_t)(uint8_t flags,
                                    const obsw_tc_t *tc,
                                    void *ctx);

/* ------------------------------------------------------------------ */
/* Handler and routing table                                           */
/* ------------------------------------------------------------------ */

/**
 * TC handler function.
 *
 * @param tc       Parsed TC command.
 * @param respond  Callback to emit TM ack/nak.
 * @param ctx      Handler-specific context (from route table entry).
 * @return 0 on success, negative on error (triggers NACK).
 */
typedef int (*obsw_tc_handler_fn)(const obsw_tc_t *tc,
                                   obsw_tc_responder_t respond,
                                   void *ctx);

/** Single entry in the static routing table. */
typedef struct {
    uint16_t           apid;        /**< 0xFFFF = match any APID       */
    uint8_t            service;     /**< PUS service type               */
    uint8_t            subservice;  /**< PUS subservice type            */
    obsw_tc_handler_fn handler;
    void              *ctx;         /**< Passed through to handler      */
} obsw_tc_route_t;

/**
 * Acceptance gate, consulted before route lookup.
 *
 * @param tc   Parsed TC command.
 * @param ctx  Opaque context provided to obsw_tc_dispatcher_set_gate().
 * @return true to let the TC through, false to reject it.
 */
typedef bool (*obsw_tc_gate_t)(const obsw_tc_t *tc, void *ctx);

/* ------------------------------------------------------------------ */
/* Dispatcher                                                          */
/* ------------------------------------------------------------------ */

/** Opaque dispatcher state. Embed in your application struct. */
typedef struct {
    obsw_tc_route_t      *table;
    size_t                table_len;
    obsw_tc_responder_t   responder;
    void                 *responder_ctx;
    obsw_tc_gate_t        gate;          /**< NULL = accept every TC     */
    void                 *gate_ctx;
} obsw_tc_dispatcher_t;

/**
 * Initialise the dispatcher.
 *
 * @param d              Dispatcher to initialise.
 * @param table          Caller-owned static routing table.
 * @param table_len      Number of entries in table.
 * @param responder      TM ack/nak callback.
 * @param responder_ctx  Passed through to every responder call.
 * @return OBSW_TC_OK or OBSW_TC_ERR_NULL.
 */
int obsw_tc_dispatcher_init(obsw_tc_dispatcher_t *d,
                             obsw_tc_route_t *table,
                             size_t table_len,
                             obsw_tc_responder_t responder,
                             void *responder_ctx);

/**
 * Check that @p pkt is a complete PUS TC space packet (TC type, secondary
 * header present, length consistent, packet error control correct) without
 * dispatching it. Used by services that store TCs for later dispatch (S11,
 * S19).
 *
 * @param service  If non-NULL, receives the packet's service type.
 * @return OBSW_TC_OK, OBSW_TC_ERR_NULL, OBSW_TC_ERR_PARSE or OBSW_TC_ERR_CRC.
 */
int obsw_tc_packet_check(const uint8_t *pkt, size_t len, uint8_t *service);

/**
 * Install an acceptance gate (e.g. obsw_fsm_tc_gate for the SAFE whitelist).
 *
 * @param d         Initialised dispatcher.
 * @param gate      Gate callback, or NULL to remove it.
 * @param gate_ctx  Passed through to every gate call.
 * @return OBSW_TC_OK or OBSW_TC_ERR_NULL.
 */
int obsw_tc_dispatcher_set_gate(obsw_tc_dispatcher_t *d,
                                obsw_tc_gate_t gate,
                                void *gate_ctx);

/**
 * Feed one TC space packet (CCSDS 133.0-B, PUS-C secondary header) into
 * the dispatcher, not a TC transfer frame (see ccsds/tc_frame.h for those).
 * The packet must end with a 2-byte packet error control field: CRC-16/CCITT
 * (init 0xFFFF, big-endian, obsw_crc16_ccitt()) over every preceding byte.
 *
 * The dispatcher parses the space packet, checks the CRC, asks the gate (if
 * any), looks up the route, and calls the matching handler. A TC with a bad
 * CRC, refused by the gate or matching no route is passed to the responder
 * with OBSW_TC_ACK_REJECT and one OBSW_TC_REJECT_* reason; the handler is
 * not called. Packets that fail to parse are dropped without a response.
 *
 * @param d          Initialised dispatcher.
 * @param frame      TC space packet bytes, starting at the primary header.
 * @param frame_len  Length of the packet in bytes.
 * @return OBSW_TC_OK, OBSW_TC_ERR_CRC, OBSW_TC_ERR_GATED,
 *         OBSW_TC_ERR_NO_ROUTE, OBSW_TC_ERR_PARSE, or OBSW_TC_ERR_HANDLER.
 */
int obsw_tc_dispatcher_feed(obsw_tc_dispatcher_t *d,
                             const uint8_t *frame,
                             size_t frame_len);

#ifdef __cplusplus
}
#endif

#endif /* OBSW_TC_DISPATCHER_H */
