/* A code plug's receive-only locks and channels on the card: see cp_state.h */
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "remote.h"
#include "cp_state.h"
#include "sd_paths.h"
#include "tx_guard.h"
#undef LOG_TAG
#define LOG_TAG "cp"
#include "log.h"

#define CPS_DATE 0x5B87                 /* as settings.c's: no clock yet */

static struct {
    char magic[8];
    uint32_t size, crc;                 /* of all after it: seq and v */
    uint32_t seq;
    struct tx_guard_cp_saved v;
    uint8_t rest[-(20 + sizeof(struct tx_guard_cp_saved)) % 512];       /* fat_load reads whole sectors */
} cps __attribute__((aligned(4)));
#define CPS_SIZE offsetof(__typeof__(cps), rest)       /* the file's */
#define CPS_DATA (sizeof cps.seq + sizeof cps.v)
_Static_assert(CPS_SIZE == 16 + CPS_DATA && sizeof cps % 512 == 0, "the file, and whole sectors");
static const char cps_magic[8] = { 'S', 'B', 'X', 'C', 'P', 'L', 'K', '2' };
static struct tx_guard_cp_saved cps_room;       /* the ones in force: tx_guard.c's (tx_guard_cp_room) */
static uint32_t cps_seq;                /* the highest number used or read so far */
static int cps_loaded;
static unsigned cps_done;               /* tx_guard_cp_rev() of what the card has */
static unsigned cps_tried;              /* ... and of the last write it did not take */
static TickType_t cps_tried_at;
static volatile int cps_failing;
static const char *volatile cps_trouble;

/* the file into cps: 0; 1 there is none; -1 there is, and it is not good */
static int read_state(void)
{
    uint32_t cluster, size;
    int r = fat_find_in(ic705_dir, SDP_CP_STATE, 0, &cluster, &size);

    if (r)
        return r == E_NOFILE ? 1 : -1;
    if (size != CPS_SIZE || fat_load(cluster, size, (uint8_t *)&cps, sizeof cps))
        return -1;
    return memcmp(cps.magic, cps_magic, sizeof cps_magic) || cps.size != CPS_DATA ||
           crc32((const uint8_t *)&cps.seq, CPS_DATA) != cps.crc ? -1 : 0;
}

int cp_state_load(const struct settings *s)
{
    const char *why = 0;
    int r = -1;

    if (!ic705_dir) {
        why = "no card";
    } else {
        for (int i = 0; i < 3 && r < 0; i++)    /* a card's read error may pass */
            r = read_state();
        if (r < 0)
            why = SDP_CP_STATE " cannot be read";
        else if (r > 0 && s->cp_mark == CP_MARK_SAVED)
            why = SDP_CP_STATE " is missing";
        else if (r > 0 && settings_unread())
            why = "the settings cannot be read";
    }
    cps_seq = s->cp_seq;
    if (r) {
        memset(&cps.v, 0, sizeof cps.v);
    } else if ((int32_t)(cps.seq - s->cp_seq) < 0) {
        why = SDP_CP_STATE " is older than the last pick or UNLOCK";    /* what it has is in force too */
    } else {
        cps_seq = cps.seq;
    }
    tx_guard_cp_room(&cps_room);
    tx_guard_cp_put(&cps.v);
    if (why) {
        tx_guard_cp_hold();
        LOGE("code plug locks: %s: every key-up refused until CODE PLUG's UNLOCK", why);
    }
    cps_trouble = why;
    cps_done = tx_guard_cp_rev();
    cps_failing = 0;
    cps_loaded = 1;
    if (!why && tx_guard_cp_any())
        settings_cp_mark(1);            /* an older copy of the settings: put right */
    if (!why && !r)
        settings_cp_seq(cps_seq, 0);
    return tx_guard_cp_held();          /* or held already when it was written, not UNLOCKed since */
}

static int write_state(void)
{
    unsigned rev = tx_guard_cp_get(&cps.v);
    int r = E_NOCARD;

    memcpy(cps.magic, cps_magic, sizeof cps_magic);
    cps.size = CPS_DATA;
    cps.seq = ++cps_seq;                /* a try the card said failed may be there all the same: never the same number twice */
    cps.crc = crc32((const uint8_t *)&cps.seq, CPS_DATA);
    if (ic705_dir)
        r = fat_done(fat_write(ic705_dir, SDP_CP_STATE, (const uint8_t *)&cps, CPS_SIZE, CPS_DATE, 0));
    if (r) {
        if (!cps_failing || cps_tried != rev) {
            LOGE("code plug locks: not saved: %s", error_name(r));
            /* the settings say a newer one is missing, so a start before it is
               there refuses every key-up; and saved at once */
            if (tx_guard_cp_any())
                settings_cp_mark(1);
            settings_cp_seq(cps.seq, 1);
        }
        cps_failing = 1;
        cps_tried = rev;
        cps_tried_at = xTaskGetTickCount();
        return 0;
    }
    cps_failing = 0;
    cps_done = rev;
    settings_cp_mark(tx_guard_cp_any());        /* after the file: never a mark without one */
    settings_cp_seq(cps.seq, 0);
    return 1;
}

void cp_state_poll(void)
{
    if (!cps_loaded || tx_guard_cp_rev() == cps_done)
        return;
    if (cps_failing && tx_guard_cp_rev() == cps_tried && xTaskGetTickCount() - cps_tried_at < pdMS_TO_TICKS(CP_STATE_RETRY_MS))
        return;
    write_state();
}

int cp_state_saved(void)
{
    if (!cps_loaded)
        return 0;
    return tx_guard_cp_rev() == cps_done || write_state();
}

int cp_state_unsaved(void)
{
    return cps_failing;
}

const char *cp_state_trouble(void)
{
    return cps_trouble;
}
