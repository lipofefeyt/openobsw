/*
 * TMTC task — TC uplink and TM downlink over USART3 (wire protocol v4).
 *
 * This task has the highest priority (4) and owns the physical UART link.
 * It polls for incoming bytes, assembles type-framed TC packets, pushes them
 * onto a queue for the PUS task, then drains any pending TM back to ground.
 *
 * To avoid starving lower-priority tasks while the UART is idle, the task
 * yields for up to 1 ms using ulTaskNotifyTake(). The PUS task sends a
 * notification after each TC dispatch to trigger an immediate TM drain.
 *
 * Wire protocol v4 uplink frame:
 *   [0x01][uint16 BE len][TC frame bytes]
 *
 * Wire protocol v4 downlink frame:
 *   [0x04][uint16 BE len][TM packet bytes]
 *   [0xFF]                                  end-of-tick
 *
 * Every frame is read to its end, also one too long to keep, so the stream
 * stays in step, and every frame is answered with one 0xFF (#152). A TC that
 * finds the PUS queue full is rejected with TM(1,2) code 0x0008 instead of
 * being dropped without a report.
 *
 * Bytes after the first of a frame are waited for by blocking on the RXNE
 * interrupt, not by spinning, so the lower-priority tasks (FDIR, which kicks
 * the IWDG, among them) run while a frame trickles in. A frame whose next
 * byte does not arrive within TMTC_BYTE_TIMEOUT_MS is abandoned, answered
 * with its 0xFF and counted as a framing error (#183).
 */

#include "obsw/task/tmtc.h"
#include "obsw/task/fdir.h"
#include "obsw/pus/s1.h"
#include "obsw/srdb_generated.h"
#include "obsw/task/pus.h"
#include "obsw/tc/dispatcher.h"
#include "obsw/tm/store.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* Wire protocol type bytes */
#define WIRE_TC 0x01U
#define WIRE_TM 0x04U

/* USART3 registers used directly by the TMTC task and its RX ISR */
#define USART3_BASE    0x40004800UL
#define USART3_CR1_REG (*(volatile uint32_t *)(USART3_BASE + 0x00U))
#define USART3_ISR_REG (*(volatile uint32_t *)(USART3_BASE + 0x1CU))
#define USART_RXNE     (1U << 5)
#define USART_RXNEIE   (1U << 5) /* same bit position in CR1 */

/* NVIC registers for USART3 (IRQ 39).
 * IPR9 holds priorities for IRQs 36-39; IRQ 39 = bits [31:24].
 * ISER1 enables IRQs 32-63; bit 7 = IRQ 39. */
#define NVIC_ISER1 (*(volatile uint32_t *)0xE000E104UL)
#define NVIC_IPR9  (*(volatile uint32_t *)0xE000E424UL)

#define TMTC_STACK_DEPTH 512U
#define TMTC_PRIORITY    4U   /* Highest — owns the physical UART link */

#define TC_QUEUE_DEPTH 4U

/* Longest gap allowed between two bytes of one frame (#183): about 575 byte
 * times at 115200 baud 8N1. A frame that stalls longer is abandoned. */
#define TMTC_BYTE_TIMEOUT_MS 50U

/* ── Static allocation ────────────────────────────────────────────── */

static StaticTask_t  s_tcb;
static StackType_t   s_stack[TMTC_STACK_DEPTH];
static TaskHandle_t  s_handle;

static StaticQueue_t s_queue_struct;
static uint8_t       s_queue_storage[TC_QUEUE_DEPTH * sizeof(obsw_tc_frame_item_t)];
static QueueHandle_t s_tc_queue;

static uint8_t s_tm_pkt[OBSW_TM_MAX_PACKET_LEN]; /* static — keeps 1 KB off task stack */

/* Static too: the queue-full report runs obsw_pus_tm_build (1 KB packet
 * buffer on the stack), which with this item on the stack would leave too
 * little of the 2 KB task stack. */
static obsw_tc_frame_item_t s_item;

/* Reports TCs this task cannot hand on (#152). Its own context, so the PUS
 * task's S1 context stays single-task; both write the shared, locked store. */
static obsw_s1_ctx_t s_s1;

static obsw_io_ops_t   *s_io;
static obsw_tm_store_t *s_tm_store;
static obsw_dash_link_t s_link; /* written only by this task */

/* ── UART primitives ──────────────────────────────────────────────── */

/* Wait for one byte and read it. Blocks on the RXNE interrupt instead of
 * spinning, so lower-priority tasks run meanwhile (#183). Re-arming RXNEIE
 * with a byte already there fires the interrupt at once, and the ISR gives
 * (counts) the notification, so ulTaskNotifyTake() cannot miss it. Any other
 * wake-up (a PUS notification) just loops. Returns false if no byte arrived
 * within TMTC_BYTE_TIMEOUT_MS. */
static bool uart_getc_wait(uint8_t *b)
{
    const TickType_t limit = pdMS_TO_TICKS(TMTC_BYTE_TIMEOUT_MS);
    const TickType_t start = xTaskGetTickCount();
    while (!(USART3_ISR_REG & USART_RXNE)) {
        TickType_t waited = xTaskGetTickCount() - start;
        if (waited >= limit)
            return false;
        USART3_CR1_REG |= USART_RXNEIE;
        (void)ulTaskNotifyTake(pdTRUE, limit - waited);
    }
    s_io->read(b, 1, s_io->ctx);
    return true;
}

static void uart_write(const uint8_t *buf, uint16_t len)
{
    s_io->write(buf, len, s_io->ctx);
}

/* Read and drop a body too long to keep, so its bytes are not parsed as
 * new frames (#152). Returns false if the body stalls (#183). */
static bool uart_discard(uint16_t n)
{
    uint8_t b;
    for (uint16_t i = 0; i < n; i++) {
        if (!uart_getc_wait(&b))
            return false;
    }
    return true;
}

/* Read the rest of a frame after its type byte: length, then the body into
 * s_item, or dropped if too long to keep. Returns false if the frame stalls;
 * *kept is true when s_item holds the body. */
static bool read_frame(bool *kept)
{
    uint8_t hi, lo;
    *kept = false;
    if (!uart_getc_wait(&hi) || !uart_getc_wait(&lo))
        return false;
    uint16_t flen = (uint16_t)((uint16_t)(hi << 8) | lo);
    if (flen == 0 || flen > OBSW_TC_FRAME_MAX)
        return uart_discard(flen); /* keep the stream in step (#152) */
    s_item.len = flen;
    for (uint16_t i = 0; i < flen; i++) {
        if (!uart_getc_wait(&s_item.data[i]))
            return false;
    }
    *kept = true;
    return true;
}

/* ── TC hand-over ─────────────────────────────────────────────────── */

/* TM(1,2) code 0x0008 for a well-formed TC the PUS queue had no room for.
 * A malformed packet gets no report, as from the dispatcher. */
static void report_queue_full(const uint8_t *pkt, uint16_t len)
{
    if (obsw_tc_packet_check(pkt, len, NULL) != OBSW_TC_OK)
        return;
    obsw_tc_t tc = {
        .apid       = (uint16_t)(((uint16_t)(pkt[0] & 0x07U) << 8) | pkt[1]),
        .seq_count  = (uint16_t)(((uint16_t)(pkt[2] & 0x3FU) << 8) | pkt[3]),
        .service    = pkt[7],
        .subservice = pkt[8],
    };
    s_s1.timestamp = obsw_pus_obt_seconds();
    (void)obsw_s1_accept_failure(&s_s1, &tc, OBSW_S1_FAIL_BUSY);
}

/* ── TM downlink ──────────────────────────────────────────────────── */

#ifdef OBSW_UART_ASCII_DEBUG
/* Emit "# TM(svc,subsvc)\r\n" after each binary frame so picocom users
 * see a human-readable label.  Only in OBSW_UART_ASCII_DEBUG builds: the
 * text shares USART3 with wire protocol v4 and a strict parser would see it
 * as framing garbage, so the default build keeps the stream binary-only. */
static void tm_uart_label(uint8_t svc, uint8_t subsvc)
{
    uint8_t buf[16];
    uint8_t i = 0;
    buf[i++] = '#'; buf[i++] = ' ';
    buf[i++] = 'T'; buf[i++] = 'M'; buf[i++] = '(';
    if (svc    >= 10U) buf[i++] = (uint8_t)('0' + svc    / 10U);
    buf[i++] = (uint8_t)('0' + svc    % 10U);
    buf[i++] = ',';
    if (subsvc >= 10U) buf[i++] = (uint8_t)('0' + subsvc / 10U);
    buf[i++] = (uint8_t)('0' + subsvc % 10U);
    buf[i++] = ')'; buf[i++] = '\r'; buf[i++] = '\n';
    uart_write(buf, i);
}
#endif /* OBSW_UART_ASCII_DEBUG */

static void flush_tm(void)
{
    uint16_t plen = 0;
    while (obsw_tm_store_dequeue(s_tm_store, s_tm_pkt, sizeof(s_tm_pkt), &plen)
           == OBSW_TM_OK) {
        uint8_t hdr[3] = {WIRE_TM, (uint8_t)(plen >> 8), (uint8_t)(plen & 0xFFU)};
        uart_write(hdr, 3);
        uart_write(s_tm_pkt, plen);
        obsw_dash_link_note_tm(&s_link, s_tm_pkt, plen);
#ifdef OBSW_UART_ASCII_DEBUG
        if (plen >= 9U)
            tm_uart_label(s_tm_pkt[7], s_tm_pkt[8]);
#endif
    }
}

/* ── Task body ────────────────────────────────────────────────────── */

static void tmtc_task(void *param)
{
    (void)param;

    static const uint8_t EOT = 0xFF;

    for (;;) {
        obsw_fdir_heartbeat(OBSW_FDIR_TASK_TMTC);

        /* Sleep when UART RX is empty — gives lower-priority tasks CPU time.
         * Re-arm the RXNE interrupt before sleeping so the first incoming
         * byte wakes us within microseconds (the ISR disables it again to
         * avoid per-byte re-entry).  PUS also notifies, to drain TM. */
        if (!(USART3_ISR_REG & USART_RXNE)) {
            USART3_CR1_REG |= USART_RXNEIE;
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1));
            flush_tm();
            continue;
        }

        uint8_t type;
        bool kept = false;
        if (!uart_getc_wait(&type) || !read_frame(&kept)) {
            /* Stalled mid-frame (#183): drop it, answer it, carry on */
            obsw_dash_link_note_frame_error(&s_link);
            flush_tm();
            uart_write(&EOT, 1);
            continue;
        }

        if (kept && type == WIRE_TC) {
            obsw_dash_link_note_tc(&s_link);
            /* Non-blocking: this task must keep reading the UART. A TC the
             * PUS task has no room for is reported, not dropped (#152). */
            if (xQueueSend(s_tc_queue, &s_item, 0) != pdPASS)
                report_queue_full(s_item.data, s_item.len);
        }

        flush_tm();
        uart_write(&EOT, 1);
        taskYIELD(); /* give FDIR and other lower-priority tasks a scheduling slot */
    }
}

/* ── USART3 RX interrupt ──────────────────────────────────────────── */

/* Fires when a byte is waiting and the task has armed RXNEIE: before it
 * sleeps idle, or while it waits for the next byte of a frame. Disables
 * itself so it fires once per wait, not once per byte. It gives (counts)
 * the notification, so a byte that arrives just before the task calls
 * ulTaskNotifyTake() still wakes it at once: with eNoAction that wake-up
 * was lost and the task slept its whole timeout (#183). */
void USART3_IRQHandler(void)
{
    USART3_CR1_REG &= ~USART_RXNEIE; /* disable — task re-enables before sleep */
    BaseType_t hp = pdFALSE;
    vTaskNotifyGiveFromISR(s_handle, &hp);
    portYIELD_FROM_ISR(hp);
}

/* ── Public API ───────────────────────────────────────────────────── */

QueueHandle_t  obsw_tmtc_get_tc_queue(void) { return s_tc_queue; }
TaskHandle_t   obsw_tmtc_get_handle(void)   { return s_handle;   }

void obsw_tmtc_get_link_stats(obsw_dash_link_t *out)
{
    taskENTER_CRITICAL();
    *out = s_link;
    taskEXIT_CRITICAL();
}

void obsw_tmtc_task_init(obsw_io_ops_t *io, obsw_tm_store_t *tm_store)
{
    s_io       = io;
    s_tm_store = tm_store;
    s_s1.tm_store    = tm_store;
    s_s1.apid        = SRDB_APID_DEFAULT;
    s_s1.msg_counter = 0;
    s_s1.timestamp   = 0;
    obsw_dash_link_init(&s_link);

    s_tc_queue = xQueueCreateStatic(TC_QUEUE_DEPTH,
                                    sizeof(obsw_tc_frame_item_t),
                                    s_queue_storage,
                                    &s_queue_struct);

    s_handle = xTaskCreateStatic(tmtc_task, "TMTC", TMTC_STACK_DEPTH,
                                 NULL, TMTC_PRIORITY, s_stack, &s_tcb);

    /* Configure USART3 IRQ (39) in NVIC.
     * Priority must be >= configMAX_SYSCALL_INTERRUPT_PRIORITY so that
     * vTaskNotifyGiveFromISR() can be called safely from the handler.
     * IPR9 covers IRQs 36-39; USART3 priority sits in bits [31:24]. */
    NVIC_IPR9 = (NVIC_IPR9 & ~(0xFFU << 24)) |
                ((uint32_t)configMAX_SYSCALL_INTERRUPT_PRIORITY << 24);
    NVIC_ISER1 |= (1U << 7);  /* enable IRQ 39 */
    /* RXNEIE is NOT enabled here; tmtc_task arms it just before sleeping. */
}
