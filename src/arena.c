#include "arena.h"

#include <stdlib.h>
#include <string.h>

struct TaipanArena {
    uint8_t *buffer;   /* backing store */
    size_t   capacity; /* total bytes */
    size_t   offset;   /* bump pointer / high-water mark */
};

/* Round `v` up to a multiple of `align` (align must be power of two). */
static size_t arena_align_up(size_t v, size_t align) {
    return (v + (align - 1)) & ~(align - 1);
}

/* Power-of-two check. */
static bool is_pow2(size_t x) {
    return x != 0 && (x & (x - 1)) == 0;
}

TaipanArena *arena_create(size_t capacity) {
    if (capacity == 0) {
        capacity = TAIPAN_ARENA_DEFAULT_CAP;
    }
    /* Align the capacity to the arena alignment. */
    capacity = arena_align_up(capacity, TAIPAN_ARENA_ALIGN);

    TaipanArena *a = (TaipanArena *)malloc(sizeof(TaipanArena));
    if (!a) {
        return NULL;
    }

    /* Use aligned allocation for the buffer so returned pointers satisfy
     * alignment requirements up to TAIPAN_ARENA_ALIGN on the first alloc. */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    a->buffer = (uint8_t *)aligned_alloc(TAIPAN_ARENA_ALIGN, capacity);
#else
    a->buffer = (uint8_t *)malloc(capacity);
#endif
    if (!a->buffer) {
        free(a);
        return NULL;
    }

    a->capacity = capacity;
    a->offset   = 0;
    return a;
}

void *arena_alloc(TaipanArena *a, size_t size, size_t alignment) {
    if (!a || size == 0) {
        return NULL;
    }
    if (alignment == 0) {
        alignment = TAIPAN_ARENA_ALIGN;
    }
    if (!is_pow2(alignment)) {
        alignment = TAIPAN_ARENA_ALIGN;
    }

    size_t aligned_offset = arena_align_up(a->offset, alignment);
    size_t needed         = aligned_offset - a->offset; /* padding */
    size_t total          = needed + size;

    if (a->offset + total > a->capacity) {
        return NULL; /* arena exhausted */
    }

    void *ptr = (void *)(a->buffer + aligned_offset);
    a->offset += total;
    return ptr;
}

void *arena_allocz(TaipanArena *a, size_t size, size_t alignment) {
    void *ptr = arena_alloc(a, size, alignment);
    if (ptr) {
        memset(ptr, 0, size);
    }
    return ptr;
}

char *arena_strdup(TaipanArena *a, const char *s) {
    if (!a || !s) {
        return NULL;
    }
    size_t len = strlen(s) + 1; /* include NUL */
    char *dst = (char *)arena_alloc(a, len, 1);
    if (dst) {
        memcpy(dst, s, len);
    }
    return dst;
}

char *arena_strndup(TaipanArena *a, const char *s, size_t len) {
    if (!a || !s) {
        return NULL;
    }
    char *dst = (char *)arena_alloc(a, len + 1, 1);
    if (dst) {
        memcpy(dst, s, len);
        dst[len] = '\0';
    }
    return dst;
}

size_t arena_mark(TaipanArena *a) {
    return a ? a->offset : 0;
}

void arena_rollback(TaipanArena *a, size_t mark) {
    if (!a) {
        return;
    }
    if (mark > a->capacity) {
        mark = a->capacity;
    }
    a->offset = mark;
}

void arena_reset(TaipanArena *a) {
    if (a) {
        a->offset = 0;
    }
}

void arena_destroy(TaipanArena *a) {
    if (!a) {
        return;
    }
    free(a->buffer);
    free(a);
}

size_t arena_used(const TaipanArena *a) {
    return a ? a->offset : 0;
}

size_t arena_capacity(const TaipanArena *a) {
    return a ? a->capacity : 0;
}
