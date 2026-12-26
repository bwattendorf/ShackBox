/* A small file overwritten in place, then deleted: see fat_wipe.h */
#include "errors.h"
#include "fat.h"
#include "fat_wipe.h"
#include "lib.h"
#include "sd.h"

int fat_wipe(uint32_t dir, const char *name)
{
    static uint32_t lba[FAT_WIPE_MAX / 512], sec[512 / 4];      /* the card's one task's */
    uint32_t cluster, size, spc = 0;
    int n, r;

    if ((r = fat_find_in(dir, name, 0, &cluster, &size)))
        return r;
    if (size) {
        if (size > FAT_WIPE_MAX)
            return E_TOOBIG;
        n = fat_map(cluster, size, lba, (int)(sizeof lba / sizeof lba[0]), &spc);
        if (n < 0)
            return n;
        for (uint32_t s = 0; s < (size + 511) / 512; s++) {
            uint32_t at = lba[s / spc] + s % spc;

            memset(sec, 0, sizeof sec);
            if ((r = sd_write(at, 1, sec)))
                return r;
            sec[0] = 1;
            if ((r = sd_read(at, 1, sec)))
                return r;
            for (unsigned i = 0; i < sizeof sec / sizeof sec[0]; i++)
                if (sec[i])
                    return E_UNUSABLE;
        }
    }
    return fat_done(fat_delete(dir, name));
}
