/* A stand-in for shackbox-modes' online-update planner (shackbox_update.h),
 * for the screen simulator, which links no Rust library. app/update.c,
 * app/upd_sweep.c and app/update_cmd.c are built into the simulator (the
 * wildcard over app in sim/sim.mk), so these symbols have to resolve. The
 * simulator has no way to fetch a manifest or files, so the planner here
 * is inert: it never offers an update, is always idle, and drives
 * update.c's action loop straight to "nothing to do" (SBX_UPD_NONE). It
 * is NOT the planner: the real rules live in shackbox-modes (crates/update)
 * and are exercised by tests/test_update.c against its PC build.
 *
 * Including the real header keeps these stand-ins honest: each definition
 * below is of a header prototype, so the compiler refuses to build a
 * stand-in whose signature has drifted from shackbox_update.h, and a new
 * sbx_upd_* the firmware starts to call shows up as a link error here
 * (add its stand-in) rather than silently. */
#include "settings.h"
#include <string.h>
#include "shackbox_update.h"

int sbx_upd_init(const uint8_t *keys32, int32_t nkeys, uint32_t installed_seq, int32_t channel,
                 int32_t auto_check)
{
    return 0;                           /* ready; nothing to fetch in the simulator */
}

int sbx_upd_offer(const uint8_t *manifest, uint32_t len, const uint8_t *installed_or_null,
                  uint32_t ilen, uint32_t now_s)
{
    return -2;                          /* no offer */
}

int sbx_upd_offer_info(struct sbx_upd_info *out)
{
    if (out)
        memset(out, 0, sizeof *out);
    return -2;                          /* no offer */
}

int sbx_upd_file_info(uint32_t i, char *path48_out, uint32_t *size_out)
{
    if (path48_out)
        path48_out[0] = 0;
    if (size_out)
        *size_out = 0;
    return -10;                         /* no such file */
}

int sbx_upd_start(int32_t battery_ok, int32_t transmitting, int32_t consent)
{
    return -2;                          /* no offer to start */
}

int sbx_upd_next(int32_t battery_ok, int32_t transmitting, struct sbx_upd_action *out)
{
    if (out)
        memset(out, 0, sizeof *out);    /* kind = SBX_UPD_NONE */
    return SBX_UPD_NONE;                /* the action loop stops at once */
}

int sbx_upd_done(int32_t ok)
{
    return 0;
}

int sbx_upd_data(const uint8_t *data, uint32_t len, int32_t battery_ok, int32_t transmitting)
{
    return 0;
}

int sbx_upd_is_downloading(void)
{
    return 0;
}

int sbx_upd_file_end(void)
{
    return 0;
}

int sbx_upd_download_failed(void)
{
    return 0;
}

int sbx_upd_rollback(const uint8_t *installed, uint32_t ilen, const uint8_t *previous, uint32_t plen,
                     int32_t battery_ok, int32_t transmitting)
{
    return -8;                          /* nothing to roll back */
}

int sbx_upd_recover(const uint8_t *pending, uint32_t plen, const uint8_t *installed_or_null,
                    uint32_t ilen, const uint8_t *previous_or_null, uint32_t prevlen)
{
    return 0;                           /* nothing pending to recover */
}

int sbx_upd_state(void)
{
    return 0;                           /* idle */
}

int sbx_upd_reason(void)
{
    return 0;                           /* none */
}

void sbx_upd_progress(uint32_t *done, uint32_t *total)
{
    if (done)
        *done = 0;
    if (total)
        *total = 0;
}

/* The lent-memory calls (sbx_upd_*_in, a work area the caller lends),
 * which app/update.c uses: from the HamClock app branch, which needed
 * them for the simulator to link. Same rule: inert, never an offer. */
#include <stdint.h>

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
                    int32_t auto_check, const uint8_t *model, uint32_t model_len)
{
    (void)keys32; (void)nkeys; (void)installed_seq; (void)channel; (void)auto_check;
    (void)model; (void)model_len;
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

int sbx_upd_verify_data_in(void *work, const uint8_t *data, uint32_t len)
{
    (void)work; (void)data; (void)len;
    return -9;                          /* nothing verifying */
}
int sbx_upd_is_verifying_in(void *work) { (void)work; return 0; }
int sbx_upd_verify_end_in(void *work) { (void)work; return -9; }
int sbx_upd_verify_failed_in(void *work) { (void)work; return -9; }
int sbx_upd_confirm_in(void *work) { (void)work; return -9; }
int sbx_upd_verify_missing_in(void *work) { (void)work; return -9; }
int sbx_upd_kept_text_in(void *work, uint8_t *out, uint32_t cap) { (void)work; (void)out; (void)cap; return -10; }
int sbx_upd_set_kept_in(void *work, const uint8_t *text, uint32_t len) { (void)work; (void)text; (void)len; return 0; }
int sbx_upd_trial_check_in(void *work, const uint8_t *trial, uint32_t len) { (void)work; (void)trial; (void)len; return 0; }
int sbx_upd_trial_rollback_in(void *work, const uint8_t *installed, uint32_t ilen, const uint8_t *previous,
                              uint32_t plen, int32_t battery_ok, int32_t transmitting)
{
    (void)work; (void)installed; (void)ilen; (void)previous; (void)plen; (void)battery_ok; (void)transmitting;
    return -8;                          /* nothing to roll back */
}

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

/* upd_run.h for SET > Online Update's page: idle, nothing checked yet,
 * this build release 0 on the beta channel with the release key */
#include "upd_run.h"

int upd_run_ask(int op, int consent)
{
    return -1;                          /* no card or Wi-Fi here */
}

void upd_run_status(struct upd_run_status *out)
{
    memset(out, 0, sizeof *out);
}

void upd_run_poll(void)
{
}

int upd_run_start(void)
{
    return 0;
}

void upd_run_alive(int who)
{
}

void upd_run_leaving(void)
{
}

int upd_run_off_wait(unsigned ms)
{
    return 1;
}

int upd_working(void)
{
    return 0;
}

uint32_t upd_run_seq(void)
{
    return 0;
}

int upd_run_channel(void)
{
    return 1;
}

int upd_run_keys(void)
{
    return 1;
}

/* BETA BUILDS: the setting, as app/upd_run.c reads it */
int upd_run_beta(void)
{
    uint8_t on = 0;

    SETTINGS_FIELD(upd_beta, &on);
    return on == 1;
}
