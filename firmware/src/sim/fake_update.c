/* A stand-in for shackbox-modes' online update engine
 * (include/shackbox_update.h, crates/update) where the library is not
 * linked: the screen simulator (it links no Rust library). It reports an
 * idle engine with no offer, so the UPDATE page opens and closes without
 * the real crate; nothing here fetches, verifies or writes anything.
 *
 * This file was added with the HamClock app work (docs/cloud/hamclock-app.md)
 * only to make the simulator link again: master's sim referenced these
 * symbols with no fake. The real behaviour lives in crates/update and its
 * host tests. Made-up, do-nothing values only. */
#include <stdint.h>
#include "shackbox_update.h"

int sbx_upd_init(const uint8_t *keys32, int32_t nkeys, uint32_t installed_seq, int32_t channel,
                 int32_t auto_check)
{
    (void)keys32; (void)nkeys; (void)installed_seq; (void)channel; (void)auto_check;
    return 0;
}

int sbx_upd_ed25519_verify(const uint8_t *pk32, const uint8_t *msg, uint32_t len, const uint8_t *sig64)
{
    (void)pk32; (void)msg; (void)len; (void)sig64;
    return -1;                          /* no signature check in the simulator */
}

void sbx_upd_set_auto(int32_t on) { (void)on; }

int sbx_upd_check_due(uint32_t now_s) { (void)now_s; return 0; }

int sbx_upd_offer(const uint8_t *manifest, uint32_t len, const uint8_t *installed_or_null, uint32_t ilen,
                  uint32_t now_s)
{
    (void)manifest; (void)len; (void)installed_or_null; (void)ilen; (void)now_s;
    return -2;                          /* no offer */
}

int sbx_upd_error_line(void) { return 0; }

int sbx_upd_offer_info(struct sbx_upd_info *out)
{
    (void)out;
    return -2;                          /* no offer */
}

int sbx_upd_file_info(uint32_t i, char *path48_out, uint32_t *size_out)
{
    (void)i;
    if (path48_out)
        path48_out[0] = 0;
    if (size_out)
        *size_out = 0;
    return -2;
}

int sbx_upd_start(int32_t battery_ok, int32_t transmitting, int32_t consent)
{
    (void)battery_ok; (void)transmitting; (void)consent;
    return -2;
}

int sbx_upd_next(int32_t battery_ok, int32_t transmitting, struct sbx_upd_action *out)
{
    (void)battery_ok; (void)transmitting; (void)out;
    return -9;                          /* unexpected: nothing running */
}

int sbx_upd_done(int32_t ok) { (void)ok; return -9; }

int sbx_upd_data(const uint8_t *data, uint32_t len, int32_t battery_ok, int32_t transmitting)
{
    (void)data; (void)len; (void)battery_ok; (void)transmitting;
    return -9;
}

int sbx_upd_is_downloading(void) { return 0; }
int sbx_upd_file_end(void) { return -9; }
int sbx_upd_download_failed(void) { return -9; }
int sbx_upd_abort(void) { return 0; }

int sbx_upd_rollback(const uint8_t *installed, uint32_t ilen, const uint8_t *previous, uint32_t plen,
                     int32_t battery_ok, int32_t transmitting)
{
    (void)installed; (void)ilen; (void)previous; (void)plen; (void)battery_ok; (void)transmitting;
    return -8;                          /* nothing to roll back */
}

int sbx_upd_recover(const uint8_t *pending, uint32_t plen, const uint8_t *installed_or_null, uint32_t ilen,
                    const uint8_t *previous_or_null, uint32_t prevlen)
{
    (void)pending; (void)plen; (void)installed_or_null; (void)ilen; (void)previous_or_null; (void)prevlen;
    return 0;
}

int sbx_upd_state(void) { return 0; }   /* idle */
int sbx_upd_reason(void) { return 0; }

void sbx_upd_progress(uint32_t *done, uint32_t *total)
{
    if (done)
        *done = 0;
    if (total)
        *total = 0;
}
