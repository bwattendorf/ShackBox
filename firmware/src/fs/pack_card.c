/* Load a pack from the card through its PACK.TXT: see pack_card.h */
#undef LOG_TAG
#define LOG_TAG "pack"
#include "FreeRTOS.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "pack.h"
#include "pack_card.h"
#include "sd_paths.h"

/* PACK.TXT's block: whole sectors, so fat_load reads them straight in. */
#define ROOM (((PACK_MAX + 511) / 512) * 512)

_Static_assert(ROOM >= PACK_MAX, "the block holds the file");

static void empty(struct pack *p)
{
    static const struct pack zero;

    *p = zero;
}

int pack_card_read(uint32_t dir, enum pack_kind want, struct pack *p, char *why, int why_n)
{
    uint32_t cluster, size;
    uint8_t *buf;
    int r, used;

    empty(p);
    r = fat_find_in(dir, SDP_PACK, 0, &cluster, &size);
    if (r) {
        int ans = r == E_NOCARD ? PACK_CARD_NOCARD : r == E_NOFILE ? PACK_CARD_NONE : PACK_CARD_ERROR;

        if (why_n > 0)
            format(why, why_n, "%s", pack_card_why(ans));
        return ans;
    }
    if (size > PACK_MAX) {              /* too big is not read: keep the default */
        if (why_n > 0)
            format(why, why_n, "%lu bytes (at most %d)", (unsigned long)size, PACK_MAX);
        return PACK_CARD_BAD;
    }
    if (!heap_room(ROOM) || !(buf = pvPortMalloc(ROOM))) {
        if (why_n > 0)
            format(why, why_n, "no heap to read it");
        return PACK_CARD_NOMEM;
    }
    if (size && (r = fat_load(cluster, size, buf, ROOM))) {
        vPortFree(buf);
        if (why_n > 0)
            format(why, why_n, "the card failed (%s)", error_name(r));
        return PACK_CARD_ERROR;
    }
    used = pack_use((const char *)buf, (int)size, want, p);
    vPortFree(buf);
    if (!used) {
        if (why_n > 0)
            format(why, why_n, "ok");
        return PACK_CARD_USE;
    }
    if (why_n > 0)
        format(why, why_n, "%s", pack_error(used));
    empty(p);
    return used == PACK_E_NOFILE ? PACK_CARD_NONE : used == PACK_E_WRONG ? PACK_CARD_WRONG : PACK_CARD_BAD;
}

const char *pack_card_why(int r)
{
    switch (r) {
    case PACK_CARD_USE:   return "ok";
    case PACK_CARD_NONE:  return "no PACK.TXT";
    case PACK_CARD_NOCARD: return "no card";
    case PACK_CARD_WRONG: return "not the kind wanted";
    case PACK_CARD_BAD:   return "not a usable manifest";
    case PACK_CARD_NOMEM: return "no heap to read it";
    case PACK_CARD_ERROR: return "the card failed";
    default:              return "?";
    }
}
