/* Host test of the update C interface: the caller-lent work area, RFC 8032
 * TEST 1 through the verifier, a signed test manifest offered, a whole
 * update run against a pretend card, a corrupted byte refused, a forged
 * manifest refused. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_update.h"
#include "test_update_fixture.h"

static void *WORK; /* the lent work area, set up in main */

static int hexb(const char *h, uint8_t *o, int n) {
    for (int i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(h + 2 * i, "%2x", &v) != 1) return -1;
        o[i] = (uint8_t)v;
    }
    return 0;
}

static uint8_t kept[SBX_UPD_KEPT_MAX]; /* KEPT.TXT, as SBX_UPD_SAVE_KEPT gave it */
static int kept_len;

/* Run the action loop; `flip` >= 0 flips that byte of file 0. Returns the
 * final state; kinds seen are written to `seen`. */
static int run(int flip, int *seen, int *nseen) {
    struct sbx_upd_action a;
    *nseen = 0;
    for (int guard = 0; guard < 200; guard++) {
        int k = sbx_upd_next_in(WORK, 1, 0, &a);
        if (k < 0) return -100;
        if (k == SBX_UPD_NONE) return sbx_upd_state_in(WORK);
        seen[(*nseen)++] = k;
        if (k == SBX_UPD_DOWNLOAD) {
            const uint8_t *src = a.index == 0 ? FILE0 : FILE1;
            uint32_t len = a.index == 0 ? sizeof FILE0 : sizeof FILE1;
            uint8_t buf[512];
            if (len > sizeof buf || len != a.size) return -101;
            memcpy(buf, src, len);
            if (flip >= 0 && a.index == 0) buf[flip] ^= 1;
            for (uint32_t off = 0; off < len && sbx_upd_is_downloading_in(WORK); off += 50) {
                uint32_t n = len - off < 50 ? len - off : 50;
                if (sbx_upd_data_in(WORK, buf + off, n, 1, 0)) return -102;
            }
            if (sbx_upd_is_downloading_in(WORK) && sbx_upd_file_end_in(WORK)) return -103;
        } else if (k == SBX_UPD_VERIFY) {
            /* Re-read the card file and feed it back for the SHA-256
             * re-check, before and after the swap (H2). */
            const uint8_t *src = a.index == 0 ? FILE0 : FILE1;
            uint32_t len = a.index == 0 ? sizeof FILE0 : sizeof FILE1;
            for (uint32_t off = 0; off < len && sbx_upd_is_verifying_in(WORK); off += 50) {
                uint32_t n = len - off < 50 ? len - off : 50;
                if (sbx_upd_verify_data_in(WORK, src + off, n)) return -106;
            }
            if (sbx_upd_is_verifying_in(WORK) && sbx_upd_verify_end_in(WORK)) return -107;
        } else if (k == SBX_UPD_HASH) { /* nothing on the pretend card before */
            if (!sbx_upd_is_verifying_in(WORK) || sbx_upd_verify_missing_in(WORK)) return -108;
        } else if (k == SBX_UPD_SAVE_KEPT) {
            if (sbx_upd_kept_text_in(WORK, kept, 8) != -10) return -109; /* no room */
            kept_len = sbx_upd_kept_text_in(WORK, kept, sizeof kept);
            if (kept_len <= 0 || strcmp(a.path, "SHACKBOX/UPDATE/KEPT.TXT")) return -110;
            if (sbx_upd_done_in(WORK, 1)) return -111;
        } else if (sbx_upd_done_in(WORK, 1)) {
            return -104;
        }
    }
    return -105;
}

int main(void) {
    /* The lent work area: a too-small buffer is refused, done on an
     * uninitialised buffer is harmless, and calls before init say -10. */
    uint32_t need = sbx_upd_work_size();
    if (need == 0) return 30;
    uint8_t small[8];
    if (need <= sizeof small) return 31; /* the state is bigger than this */
    if (sbx_upd_work_init(small, (uint32_t)sizeof small) != -2) return 32;
    if (sbx_upd_work_init(NULL, need) != -1) return 33;
    sbx_upd_work_done(small); /* never initialised: must not crash */

    void *work = malloc(need);
    if (!work) return 34;
    WORK = work;
    if (sbx_upd_work_init(work, need) != 0) return 35;
    /* Before sbx_upd_init_in the planner is not built: calls say -10, and
     * the query calls give their safe defaults. */
    if (sbx_upd_offer_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0) != -10) return 36;
    if (sbx_upd_state_in(work) != -10) return 37;
    if (sbx_upd_check_due_in(work, 0) != 0 || sbx_upd_is_downloading_in(work) != 0) return 38;

    uint8_t pk[32], sig[64];
    hexb("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", pk, 32);
    hexb("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b", sig, 64);
    if (sbx_upd_ed25519_verify(pk, (const uint8_t *)"", 0, sig) != 1) return 1;
    sig[10] ^= 1;
    if (sbx_upd_ed25519_verify(pk, (const uint8_t *)"", 0, sig) != 0) return 2;

    if (sbx_upd_init_in(work, TEST_PK, 1, 1, 0, 0, (const uint8_t *)"IC-705", 6)) return 4;
    if (sbx_upd_check_due_in(work, 0)) return 5; /* daily check OFF by default */

    uint8_t forged[sizeof MANIFEST];
    memcpy(forged, MANIFEST, sizeof forged);
    forged[20] ^= 1;
    if (sbx_upd_offer_in(work, forged, sizeof forged, 0, 0, 0) != -22) return 6;

    /* A release signed for another radio model is refused (M1): the same
     * (validly signed) manifest, offered on a build that is not IC-705. */
    if (sbx_upd_init_in(work, TEST_PK, 1, 1, 0, 0, (const uint8_t *)"IC-7110", 7)) return 39;
    if (sbx_upd_offer_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0) != -11) return 40;
    if (sbx_upd_init_in(work, TEST_PK, 1, 1, 0, 0, (const uint8_t *)"IC-705", 6)) return 41;

    if (sbx_upd_offer_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0) != 0) return 7;
    struct sbx_upd_info info;
    if (sbx_upd_offer_info_in(work, &info) || info.seq != 2 || info.nfiles != 2 ||
        info.total != sizeof FILE0 + sizeof FILE1 || strcmp(info.label, "0.2.0-test")) return 8;
    char path[SBX_UPD_PATH];
    uint32_t size;
    if (sbx_upd_file_info_in(work, 0, path, &size) || strcmp(path, "IC-705/APP.BIN") || size != sizeof FILE0) return 9;

    /* Nothing happens before the touch; refused while transmitting. */
    struct sbx_upd_action a;
    if (sbx_upd_next_in(work, 1, 0, &a) != SBX_UPD_NONE) return 10;
    if (sbx_upd_start_in(work, 1, 1, 0) != -7 || sbx_upd_start_in(work, 0, 0, 0) != -6) return 11;

    /* A flipped byte: failed, bad hash, nothing but downloads and deletes. */
    if (sbx_upd_start_in(work, 1, 0, 0)) return 12;
    int seen[64], n;
    if (run(5, seen, &n) != 3 || sbx_upd_reason_in(work) != 1) return 13;
    for (int i = 0; i < n; i++)
        if (seen[i] != SBX_UPD_DOWNLOAD && seen[i] != SBX_UPD_DELETE) return 14;

    /* Retry, clean: done, PENDING saved before any rename, restart last. */
    if (sbx_upd_start_in(work, 1, 0, 0)) return 15;
    if (run(-1, seen, &n) != 4) return 16;
    int save = -1, first_rename = -1;
    for (int i = 0; i < n; i++) {
        if (seen[i] == SBX_UPD_SAVE_PENDING && save < 0) save = i;
        if ((seen[i] == SBX_UPD_RENAME || seen[i] == SBX_UPD_MOVE_IF) && first_rename < 0) first_rename = i;
    }
    if (save < 0 || first_rename < save || seen[n - 1] != SBX_UPD_RESTART) return 17;
    uint32_t d, t;
    sbx_upd_progress_in(work, &d, &t);
    if (d != t || t != sizeof FILE0 + sizeof FILE1) return 18;

    /* The same release again needs consent. */
    if (sbx_upd_init_in(work, TEST_PK, 1, 2, 0, 1, (const uint8_t *)"IC-705", 6)) return 19;
    if (!sbx_upd_check_due_in(work, 0)) return 20;
    if (sbx_upd_offer_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0) != 1) return 21;
    if (sbx_upd_start_in(work, 1, 0, 0) != -4) return 22;
    if (sbx_upd_check_due_in(work, 3600)) return 23;

    /* Going back: without PREVIOUS.TXT only with KEPT.TXT whole. */
    if (kept_len <= 0) return 50;
    if (sbx_upd_rollback_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 1, 0) != -8) return 51;
    kept[20] ^= 1;
    if (sbx_upd_set_kept_in(work, kept, (uint32_t)kept_len) != 0) return 52;
    if (sbx_upd_rollback_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 1, 0) != -8) return 53;
    kept[20] ^= 1;
    if (sbx_upd_set_kept_in(work, kept, (uint32_t)kept_len) != 1) return 54;
    if (sbx_upd_trial_rollback_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0, 0) != -6) return 55;
    if (sbx_upd_trial_rollback_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 1, 0) != 0) return 56;
    if (sbx_upd_state_in(work) != 2) return 57;
    /* A model name that does not fit is refused, not cut. */
    if (sbx_upd_init_in(work, TEST_PK, 1, 2, 0, 1, (const uint8_t *)"IC-705-0123456789", 17) != -10) return 58;
    /* A trial whose files are not there any more is over. */
    if (sbx_upd_init_in(work, TEST_PK, 1, 2, 0, 1, (const uint8_t *)"IC-705", 6)) return 59;
    if (sbx_upd_trial_check_in(work, MANIFEST, 10) >= 0) return 60;
    if (sbx_upd_trial_check_in(work, MANIFEST, sizeof MANIFEST)) return 61;
    if (run(-1, seen, &n) != 0 || sbx_upd_reason_in(work) != 9) return 62;
    if (sbx_upd_verify_missing_in(work) == 0) return 63; /* out of turn */

    /* After done the work area is refused (round-trip init/done). */
    sbx_upd_work_done(work);
    if (sbx_upd_state_in(work) != -10) return 24;
    if (sbx_upd_offer_in(work, MANIFEST, sizeof MANIFEST, 0, 0, 0) != -10) return 25;
    sbx_upd_work_done(work); /* a second done is harmless */
    free(work);

    printf("test_update: ok\n");
    return 0;
}
