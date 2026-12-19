/* A byte ring between two tasks: one writes, one reads (single core, so
 * a compiler barrier between the data and the index is enough). The
 * buffer and its size (a power of two) are the owner's. */
#ifndef BRING_H
#define BRING_H

#include <stdint.h>

struct bring {
    uint8_t *buf;
    uint32_t size;                      /* a power of two */
    volatile uint32_t r, w;             /* bytes read, written (they wrap) */
};

static inline void bring_init(struct bring *b, uint8_t *buf, uint32_t size)
{
    b->buf = buf;
    b->size = size;
    b->r = b->w = 0;
}

static inline uint32_t bring_used(const struct bring *b)
{
    return b->w - b->r;
}

static inline uint32_t bring_room(const struct bring *b)
{
    return b->size - (b->w - b->r);
}

/* the writer: up to @n bytes in; those taken */
static inline int bring_put(struct bring *b, const uint8_t *d, int n)
{
    uint32_t w = b->w, k = 0;

    while (k < (uint32_t)n && w - b->r < b->size)
        b->buf[w++ & (b->size - 1)] = d[k++];
    __asm__ volatile("" ::: "memory");
    b->w = w;
    return (int)k;
}

/* the reader: up to @cap bytes out; those read */
static inline int bring_get(struct bring *b, uint8_t *out, int cap)
{
    uint32_t r = b->r, k = 0;

    while (k < (uint32_t)cap && r != b->w)
        out[k++] = b->buf[r++ & (b->size - 1)];
    __asm__ volatile("" ::: "memory");
    b->r = r;
    return (int)k;
}

/* the reader: up to @cap bytes looked at, not taken */
static inline int bring_peek(const struct bring *b, uint8_t *out, int cap)
{
    uint32_t r = b->r, k = 0;

    while (k < (uint32_t)cap && r + k != b->w) {
        out[k] = b->buf[(r + k) & (b->size - 1)];
        k++;
    }
    return (int)k;
}

/* the reader: @n bytes (looked at with bring_peek) taken */
static inline void bring_drop(struct bring *b, int n)
{
    __asm__ volatile("" ::: "memory");
    b->r += (uint32_t)n;
}

#endif
