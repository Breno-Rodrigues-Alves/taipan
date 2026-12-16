#ifndef TAIPAN_ARENA_H
#define TAIPAN_ARENA_H

/*
 * arena.h — Deterministic Static Arena Allocator
 *
 * Zero-dependency bump-allocator used by ALL compiler passes for AST nodes,
 * tokens, and symbol tables. The compiler must NEVER use raw malloc/free.
 *
 * Thread-safe: no (single-threaded compiler). Deterministic: yes.
 * All allocations are released in bulk via arena_reset / arena_destroy.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define TAIPAN_ARENA_DEFAULT_CAP (64ull * 1024ull * 1024ull) /* 64 MiB */
#define TAIPAN_ARENA_ALIGN       16ull

typedef struct TaipanArena TaipanArena;

/* Create an arena with the given byte capacity. NULL on allocation failure. */
TaipanArena *arena_create(size_t capacity);

/* Bump-allocate `size` bytes, aligned to `alignment` (must be power of 2).
 * Returns NULL if the arena is exhausted. */
void *arena_alloc(TaipanArena *a, size_t size, size_t alignment);

/* Convenience: zero-filled allocation. */
void *arena_allocz(TaipanArena *a, size_t size, size_t alignment);

/* Duplicate a NUL-terminated string into the arena. Returns NULL on failure. */
char *arena_strdup(TaipanArena *a, const char *s);

/* Duplicate `len` bytes from `s` (not necessarily NUL-terminated) into the
 * arena as a NUL-terminated string. Returns NULL on failure. */
char *arena_strndup(TaipanArena *a, const char *s, size_t len);

/* Snapshot the current high-water mark. Use with arena_rollback to free
 * allocations made after the mark (LIFO discipline within a pass). */
size_t arena_mark(TaipanArena *a);

/* Roll back to a previously captured mark. All allocations after the mark
 * become available for reuse. Safe only if mark is still valid (LIFO). */
void arena_rollback(TaipanArena *a, size_t mark);

/* Release every allocation; the arena becomes empty but retains its buffer. */
void arena_reset(TaipanArena *a);

/* Destroy the arena and release its backing buffer. */
void arena_destroy(TaipanArena *a);

/* Current bytes committed (high-water mark). */
size_t arena_used(const TaipanArena *a);

/* Total capacity in bytes. */
size_t arena_capacity(const TaipanArena *a);

#endif /* TAIPAN_ARENA_H */
