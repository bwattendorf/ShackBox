/* A stand-in for shackbox-modes' online update engine
 * (include/shackbox_update.h, crates/update) where the library is not
 * linked: the screen simulator (it links no Rust library). It reports an
 * idle engine with no offer, so the UPDATE page opens and closes without
 * the real crate; nothing here fetches, verifies or writes anything.
 *
 * This file was added with the HamClock app work (docs/cloud/hamclock-app.md)
 * only to make the simulator link: master's sim referenced these symbols
 * with no fake. It follows the library's lent-memory calls (sbx_upd_*_in,
 * a work area the caller lends), as app/update.c uses them. The real
 * behaviour lives in crates/update and its host tests. Made-up, do-nothing
 * values only. */
#include <stdint.h>
#include "shackbox_update.h"

#define FAKE_WORK 64                    /* any size: nothing is kept in it */

uint32_t sbx_upd_work_size(void) { return FAKE_WORK; }

int sbx_upd_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    return len < FAKE_WORK ? -2 : 0;
}

void sbx_upd_work_done(void *work) { (void)work; }

int sbx_upd_init_in(void *work, const uint8_t *keys32, int32_t nkeys, uint32_t installed_seq, int32_t channel,
                    int32_t auto_check)
{
    (void)keys32; (void)nkeys; (void)installed_seq; (void)channel; (void)auto_check;
    return work ? 0 : -10;
}

int sbx_upd_ed25519_verify(const uint8_t *pk32, const uint8_t *msg, uint32_t len, const uint8_t *sig64)
{
    (void)pk32; (void)msg; (void)len; (void)sig64;
    return -1;                          /* no signature check in the simulator */
}

void sbx_upd_set_auto_in(void *work, int32_t on) { (void)work; (void)on; }

int sbx_upd_check_due_in(void *work, uint32_t now_s) { (void)work; (void)now_s; return 0; }

int sbx_upd_offer_in(void *work, const uint8_t *manifest, uint32_t len, const uint8_t *installed_or_null,
                     uint32_t ilen, uint32_t now_s)
{
    (void)work; (void)manifest; (void)len; (void)installed_or_null; (void)ilen; (void)now_s;
    return -2;                          /* no offer */
}

int sbx_upd_error_line_in(void *work) { (void)work; return 0; }

int sbx_upd_offer_info_in(void *work, struct sbx_upd_info *out)
{
    (void)work; (void)out;
    return -2;                          /* no offer */
}

int sbx_upd_file_info_in(void *work, uint32_t i, char *path48_out, uint32_t *size_out)
{
    (void)work; (void)i;
    if (path48_out)
        path48_out[0] = 0;
    if (size_out)
        *size_out = 0;
    return -2;
}

int sbx_upd_start_in(void *work, int32_t battery_ok, int32_t transmitting, int32_t consent)
{
    (void)work; (void)battery_ok; (void)transmitting; (void)consent;
    return -2;
}

int sbx_upd_next_in(void *work, int32_t battery_ok, int32_t transmitting, struct sbx_upd_action *out)
{
    (void)work; (void)battery_ok; (void)transmitting; (void)out;
    return -9;                          /* unexpected: nothing running */
}

int sbx_upd_done_in(void *work, int32_t ok) { (void)work; (void)ok; return -9; }

int sbx_upd_data_in(void *work, const uint8_t *data, uint32_t len, int32_t battery_ok, int32_t transmitting)
{
    (void)work; (void)data; (void)len; (void)battery_ok; (void)transmitting;
    return -9;
}

int sbx_upd_is_downloading_in(void *work) { (void)work; return 0; }
int sbx_upd_file_end_in(void *work) { (void)work; return -9; }
int sbx_upd_download_failed_in(void *work) { (void)work; return -9; }
int sbx_upd_abort_in(void *work) { (void)work; return 0; }

int sbx_upd_rollback_in(void *work, const uint8_t *installed, uint32_t ilen, const uint8_t *previous, uint32_t plen,
                        int32_t battery_ok, int32_t transmitting)
{
    (void)work; (void)installed; (void)ilen; (void)previous; (void)plen; (void)battery_ok; (void)transmitting;
    return -8;                          /* nothing to roll back */
}

int sbx_upd_recover_in(void *work, const uint8_t *pending, uint32_t plen, const uint8_t *installed_or_null,
                       uint32_t ilen, const uint8_t *previous_or_null, uint32_t prevlen)
{
    (void)work; (void)pending; (void)plen; (void)installed_or_null; (void)ilen; (void)previous_or_null;
    (void)prevlen;
    return 0;
}

int sbx_upd_state_in(void *work) { (void)work; return 0; }   /* idle */
int sbx_upd_reason_in(void *work) { (void)work; return 0; }

void sbx_upd_progress_in(void *work, uint32_t *done, uint32_t *total)
{
    (void)work;
    if (done)
        *done = 0;
    if (total)
        *total = 0;
}
