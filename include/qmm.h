#ifndef TAIPAN_QMM_H
#define TAIPAN_QMM_H

/*
 * qmm.h — Queueing Theory Memory Manager (QMM) Runtime API (C-ABI)
 *
 * O(1) segregated queue allocator. Allocations route into size-class queues
 * (2^k buckets) selected via ceil_log2(size) using BSR/LZCNT. Monotonic
 * ticket IDs prevent use-after-free.
 *
 * Exposed symbols: tp_qmm_enter, tp_qmm_alloc, tp_qmm_exit
 * (implemented in runtime/qmm_core.s, NASM x86_64 System V ABI).
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Queue lifetime tiers (match Taipan source-level `short`/`medium`/`persistent`). */
typedef enum {
    TP_QMM_SHORT    = 0,  /* ephemeral; freed on tp_qmm_exit / scope end */
    TP_QMM_MEDIUM   = 1,  /* outlives a short queue, freed at module end */
    TP_QMM_PERSISTENT = 2 /* lives for process duration */
} TpQmmTier;

/* Opaque handle to a queue. Returned by tp_qmm_enter. */
typedef struct TpQmmQueue TpQmmQueue;

/* Opaque allocation ticket. Validated on free to prevent use-after-free. */
typedef uint64_t TpQmmTicket;

/* Enter a new queue of the given tier. Returns NULL on failure. */
TpQmmQueue *tp_qmm_enter(TpQmmTier tier);

/* Allocate `size` bytes within `queue`. Returns NULL on failure.
 * On success sets *ticket (if non-NULL) to a monotonic validation token. */
void *tp_qmm_alloc(TpQmmQueue *queue, size_t size, TpQmmTicket *ticket);

/* Exit (destroy) a queue, freeing all its short/medium allocations.
 * Persistent allocations are not freed by exit (process lifetime). */
void tp_qmm_exit(TpQmmQueue *queue);

/* Validate a ticket (debug). Returns true if ticket is still live. */
bool tp_qmm_ticket_valid(TpQmmQueue *queue, TpQmmTicket ticket);

/* Total bytes currently live across all queues (diagnostics). */
size_t tp_qmm_live_bytes(void);

/* Version string. */
const char *tp_qmm_version(void);

#ifdef __cplusplus
}
#endif

#endif /* TAIPAN_QMM_H */
