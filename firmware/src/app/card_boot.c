/* The SD card's start-up check on the radio: see card_boot.h */
#define LOG_TAG "card"
#include "FreeRTOS.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "lang.h"
#include "sd.h"
#include "card_check.h"
#include "card_boot.h"

const char *volatile card_boot_note;
volatile int card_boot_bad;
static char note[200];

static int read_sector(uint32_t lba, void *buf, void *ctx)
{
    (void)ctx;
    return sd_read(lba, 1, buf);        /* buf: in the heap's block, 8-byte aligned, 512-byte parts */
}

void card_boot_check(void)
{
    struct card_check_work *w;
    struct card_check_result r;

    if (!heap_room(sizeof *w) || !(w = pvPortMalloc(sizeof *w))) {
        LOGW("card check: no room in the heap, not checked");
        return;
    }
    card_check_run(read_sector, 0, w, &r);
    vPortFree(w);
    switch (r.verdict) {
    case CC_GOOD:
        LOGI("card check: %u MB as it says (%d places read up to its end, nothing written)",
             (unsigned)card_check_mb(r.end), r.rungs);
        break;
    case CC_FAKE:
        LOGW("card check: FAKE card? It says %u MB but repeats its start at %u MB: what is written past that "
             "overwrites the start. Copy your files off and use another card.",
             (unsigned)card_check_mb(r.end), (unsigned)card_check_mb(r.wrap));
        format(note, sizeof note, tr(STR_CARD_FAKE), (unsigned)card_check_mb(r.end), (unsigned)card_check_mb(r.wrap));
        card_boot_bad = 1;
        card_boot_note = note;
        break;
    case CC_UNREADABLE:
        LOGW("card check: sector %u (%u MB in) does not read, inside the %u MB it says: a fake or failing card?",
             (unsigned)r.wrap, (unsigned)card_check_mb(r.wrap), (unsigned)card_check_mb(r.end));
        format(note, sizeof note, tr(STR_CARD_UNREADABLE), (unsigned)card_check_mb(r.wrap));
        card_boot_bad = 1;
        card_boot_note = note;
        break;
    default:
        LOGI("card check: not checked (not an MBR/FAT32 card%s)", r.fat_error ? ", or its boot sector is odd" : "");
        break;
    }
}
