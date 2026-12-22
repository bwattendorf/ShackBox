/* Host check of the SOTA C interface the way the firmware would use it
 * (no network: the made-up answer in crates/sotaspot/tests/data stands in
 * for SOTA's; nothing is sent anywhere). The token is made up here.
 *   make -C crates/shackbox-ffi/c test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_sota.h"

#define FAIL(...) do { printf("FAIL sota: " __VA_ARGS__); printf("\n"); return 1; } while (0)

int main(void)
{
    uint32_t sz = sbx_sota_work_size();
    unsigned char *mem = malloc(sz + 1);
    void *W = mem + 1; /* an odd address, as a heap may give */
    if (sbx_sota_work_init(W, sz - 1) != -2) FAIL("short work accepted");
    if (sbx_sota_work_init(W, sz) != 0) FAIL("init");

    char out[400];
    if (sbx_sota_ref_check(" w1/ha-001 ", out, sizeof out) != 9 || strcmp(out, "W1/HA-001")) FAIL("ref %s", out);
    if (sbx_sota_ref_check("W1/HA-000", out, sizeof out) != -6) FAIL("ref number");
    if (sbx_sota_ref_check("W1/HA-001", out, 9) != SBX_SOTA_TOO_SMALL) FAIL("ref small");

    /* Queue offline, nothing to send; online, the body. */
    int32_t h = sbx_sota_queue_in(W, "w1baw/p", "W1/ZZ-001", 14062000ULL, "cw", NULL, "W1BAW", 100);
    if (h <= 0) FAIL("queue %d", h);
    if (sbx_sota_queue_in(W, "W1BAW", "W1/ZZ-001", 14062000ULL, "C W", NULL, "W1BAW", 100) != -13) FAIL("mode");
    if (sbx_sota_next_in(W, 101, 0) != 0) FAIL("offline gave a spot");
    if (sbx_sota_next_in(W, 101, 1) != h) FAIL("next");
    int n = sbx_sota_body_in(W, h, out, sbx_sota_body_max());
    const char *want = "{\"id\":0,\"activatorCallsign\":\"W1BAW/P\",\"associationCode\":\"W1\","
                       "\"summitCode\":\"ZZ-001\",\"frequency\":\"14.062\",\"mode\":\"CW\","
                       "\"comments\":\"\",\"posterCallsign\":\"W1BAW\"}";
    if (n != (int)strlen(want) || strcmp(out, want)) FAIL("body %s", out);

    /* A made-up token: headers carry it, the status line never does. */
    char tok[48];
    snprintf(tok, sizeof tok, "FAKE-TEST-%08x-%08x", (unsigned)rand(), (unsigned)sz);
    n = sbx_sota_auth_headers((const uint8_t *)tok, (uint32_t)strlen(tok), out, sizeof out);
    if (n <= 0 || !strstr(out, tok) || strncmp(out, "Authorization: Bearer ", 22)) FAIL("headers");
    if (sbx_sota_auth_headers((const uint8_t *)"a\r\nb", 4, out, sizeof out) != SBX_SOTA_BAD_TOKEN) FAIL("crlf token");
    n = sbx_sota_status_in(W, (const uint8_t *)tok, (uint32_t)strlen(tok), out, sizeof out);
    if (n <= 0 || strstr(out, "FAKE") || !strstr(out, "********")) FAIL("status %s", out);
    if (strcmp(out, "SOTA: 1 waiting, 0 sent, 0 lost; login ********")) FAIL("status %s", out);

    /* Fail, retry later, give up: handed back. */
    if (sbx_sota_set_policy_in(W, 30, 600, 2, 3600) != 0) FAIL("policy");
    uint32_t at = 0;
    sbx_sota_lost lost;
    if (sbx_sota_failed_in(W, h, 101, 0, &at, &lost) != 1 || at != 131) FAIL("retry at %u", at);
    if (sbx_sota_next_in(W, 130, 1) != 0) FAIL("early");
    if (sbx_sota_next_due_in(W, 101, &at) != 1 || at != 131) FAIL("due");
    if (sbx_sota_failed_in(W, h, 131, 0, &at, &lost) != 2) FAIL("gave up");
    if (lost.reason != SBX_SOTA_LOST_GAVE_UP || lost.tries != 2 || strcmp(lost.summit, "W1/ZZ-001") ||
        strcmp(lost.activator, "W1BAW/P") || lost.freq_hz != 14062000ULL) FAIL("lost record");
    if (sbx_sota_sent_in(W, h) != SBX_SOTA_NO_SPOT) FAIL("stale handle");

    /* Expiry and a full queue. */
    int32_t h2 = sbx_sota_queue_in(W, "W1BAW", "W1/ZZ-002", 7032000ULL, "CW", "late", "W1BAW", 1000);
    if (h2 <= 0) FAIL("queue 2");
    if (sbx_sota_expired_in(W, 4000, &lost) != 0) FAIL("expired early");
    if (sbx_sota_expired_in(W, 4601, &lost) != 1 || lost.reason != SBX_SOTA_LOST_EXPIRED) FAIL("expiry");
    int full = 0;
    for (int i = 0; i < 40; i++)
        if (sbx_sota_queue_in(W, "W1BAW", "W1/ZZ-003", 7032000ULL, "CW", "", "W1BAW", 5000) == SBX_SOTA_FULL) full++;
    sbx_sota_stats st;
    if (sbx_sota_stats_in(W, &st) != 0) FAIL("stats");
    if (st.waiting + (uint32_t)full != 40 || st.full != (uint32_t)full || st.gave_up != 1 || st.expired != 1) FAIL("counts");

    /* The made-up list answer. */
    FILE *f = fopen("../../sotaspot/tests/data/spots_made_up.json", "rb");
    if (!f) FAIL("no data file");
    static uint8_t js[8192];
    uint32_t len = (uint32_t)fread(js, 1, sizeof js, f);
    fclose(f);
    uint32_t skipped = 9, more = 9;
    n = sbx_sota_list_read_in(W, js, len, &skipped, &more);
    if (n != 3 || skipped != 3 || more != 0) FAIL("list %d %u %u", n, skipped, more);
    sbx_sota_spot sp;
    if (sbx_sota_list_get_in(W, 0, &sp) != 0) FAIL("get");
    if (strcmp(sp.activator, "W1BAW/P") || strcmp(sp.summit, "W1/ZZ-001") || sp.freq_hz != 14062000ULL ||
        sp.time_utc != 1797865445LL || sp.id != 900001ULL) FAIL("spot 0");
    if (sbx_sota_list_get_in(W, 2, &sp) != 0 || sp.summit[0] != 0 || sp.time_utc != INT64_MIN) FAIL("spot 2");
    if (sbx_sota_list_get_in(W, 3, &sp) != SBX_SOTA_NO_SPOT) FAIL("past end");
    if (sbx_sota_list_read_in(W, (const uint8_t *)"{}", 2, NULL, NULL) != SBX_SOTA_BAD_LIST) FAIL("not a list");
    if (sbx_sota_list_get_in(W, 0, &sp) != SBX_SOTA_NO_SPOT) FAIL("list kept after a bad read");

    sbx_sota_work_done(W);
    if (sbx_sota_next_in(W, 0, 1) != SBX_SOTA_BAD_WORK) FAIL("done work used");
    free(mem);
    printf("sota: C interface ok (work %u bytes)\n", sz);
    return 0;
}
