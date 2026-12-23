/* WORLD.MAP from the card into the caller's buffers: see world_card.h */
#include "world_card.h"
#include "errors.h"
#include "fat.h"
#include "remote.h"
#include "sd_paths.h"

int wcard_load(uint8_t *file, uint32_t room, uint8_t *px, struct wmap_info *info, uint32_t *size)
{
    uint32_t dir, cluster, n;
    int r;

    *size = 0;
    if (!ic705_dir)
        return WCARD_NOCARD;
    r = sdp_find(SDP_MAPS, WMAP_FILE, &dir, &cluster, &n);     /* \SHACKBOX\MAPS, else \IC-705 */
    if (r == E_NOCARD)
        return WCARD_NOCARD;
    if (r)
        return WCARD_NOFILE;
    *size = n;
    /* whole sectors are read: refused unread when they do not fit */
    if (n > WMAP_MAX || (n + 511) / 512 * 512 > room)
        return WCARD_BIG;
    if (!n)
        return WMAP_E_SHORT;
    if (fat_load(cluster, n, file, room))
        return WCARD_READ;
    return wmap_parse(file, n, px, info);
}

const char *wcard_note(int r)
{
    switch (r) {
    case WCARD_OK:     return "";
    case WCARD_NOCARD: return "WORLD map: no card";
    case WCARD_NOFILE: return "WORLD map file missing";
    case WCARD_BIG:    return "WORLD.MAP: too long";
    case WCARD_READ:   return "WORLD.MAP: not read (card error)";
    default:           return wmap_error(r);
    }
}
