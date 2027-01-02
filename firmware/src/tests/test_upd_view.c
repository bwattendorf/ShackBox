/* app/upd_view.c: what SET > Online Update shows and which keys it lets
 * be touched.
 *  - every failure says why, in words, never a bare "failed": each of
 *    update.h's results, the planner's reasons and the transport's;
 *  - DOWNLOAD, INSTALL and GO BACK never while keyed, while Transmit is
 *    ON, or on a low battery; nothing while a job runs or with no release
 *    key built in; CHECK and DOWNLOAD need Wi-Fi joined; INSTALL only
 *    after a download was checked; a "too old" offer cannot be fetched;
 *  - DOWNLOAD's consent follows the verdict shown (older/same, channel);
 *  - the running version, the offer, its notes and the progress shown. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "lang.h"
#include "../app/upd_view.c"

static struct upd_run_status s;
static struct upd_view_in in;
static struct upd_view v;

static int has(const char *line, const char *part)
{
    unsigned n = strlen(part);

    for (; *line; line++)
        if (!strncmp(line, part, n))
            return 1;
    return 0;
}

static void base(void)
{
    memset(&s, 0, sizeof s);
    memset(&in, 0, sizeof in);
    in.seq = 5;
    in.keys = 1;
    in.battery_ok = 1;
    in.wifi_joined = 1;
}

static void offer(int verdict)
{
    s.offered = 1;
    s.info.seq = 7;
    s.info.verdict = verdict;
    s.info.nfiles = 3;
    s.info.total = 2410 * 1024;
    memcpy(s.info.label, "0.6.1", 6);
    s.op = UPR_CHECK;
    s.result = verdict;
}

static void test_lines(void)
{
    base();
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.running, "ShackBox (update 5)");
    CHECK(has(v.offered, "Not checked"));
    CHECK_STR(v.status, "Nothing under way");
    CHECK(v.key_on[UPV_CHECK] && !v.key_on[UPV_GET] && !v.key_on[UPV_INSTALL] && v.key_on[UPV_BACK]);
    in.seq = 0;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.running, "ShackBox (test build)");

    /* BETA BUILDS: switched while nothing runs and nothing waits for INSTALL */
    base();
    upd_view_make(&s, &in, &v);
    CHECK(v.beta_on);
    s.downloaded = 1;
    upd_view_make(&s, &in, &v);
    CHECK(!v.beta_on);
    base();
    s.busy = 1;
    s.op = UPR_GET;
    upd_view_make(&s, &in, &v);
    CHECK(!v.beta_on);
    /* no beta build up there: said so, only with it ON */
    base();
    s.op = UPR_CHECK;
    s.result = -8;
    s.net_err = UPN_HTTP;
    s.http = 404;
    upd_view_make(&s, &in, &v);
    CHECK(!has(v.status, "No beta build"));
    in.beta = 1;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No beta build is offered now");
    CHECK(!v.status_bad);
    s.http = 500;
    upd_view_make(&s, &in, &v);
    CHECK(!has(v.status, "No beta build"));

    base();
    offer(0);
    memcpy(s.notes, "Fixes: FM squelch.", 19);
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.offered, "0.6.1 (release 7, 3 files, 2410 KB): newer");
    CHECK_STR(v.notes, "Fixes: FM squelch.");
    CHECK(has(v.status, "DOWNLOAD"));
    CHECK(v.key_on[UPV_GET]);
    CHECK_EQ(v.consent, 0);
    s.notes[0] = 0;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.notes, "(no notes)");

    /* the verdicts and DOWNLOAD's consent */
    offer(1);
    upd_view_make(&s, &in, &v);
    CHECK(has(v.offered, "the same"));
    CHECK(has(v.status, "newest"));
    CHECK_EQ(v.consent, UPR_OLDER);
    offer(2);
    upd_view_make(&s, &in, &v);
    CHECK(has(v.offered, "older"));
    CHECK_EQ(v.consent, UPR_OLDER);
    offer(3);
    upd_view_make(&s, &in, &v);
    CHECK(has(v.offered, "other channel"));
    CHECK_EQ(v.consent, UPR_CHANNEL);
    CHECK(v.key_on[UPV_GET]);
    offer(4);
    upd_view_make(&s, &in, &v);
    CHECK(has(v.offered, "cannot update"));
    CHECK(!v.key_on[UPV_GET]);
    CHECK(v.status_bad);

    /* under way */
    base();
    offer(0);
    s.busy = 1;
    s.op = UPR_GET;
    s.done = 1200 * 1024;
    s.total = 2410 * 1024;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "Downloading: 1200 of 2410 KB");
    for (int k = 0; k < UPV_KEYS; k++)
        CHECK(!v.key_on[k]);            /* nothing while it runs */
    s.op = UPR_INSTALL;
    s.downloaded = 1;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "do not switch off"));
    s.op = UPR_ROLLBACK;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "kept version"));

    /* downloaded: INSTALL only */
    base();
    offer(0);
    s.op = UPR_GET;
    s.result = 0;
    s.downloaded = 1;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "touch INSTALL"));
    CHECK(!v.key_on[UPV_CHECK] && !v.key_on[UPV_GET] && v.key_on[UPV_INSTALL] && !v.key_on[UPV_BACK]);
    in.wifi_joined = 0;                 /* the files are on the card: no Wi-Fi needed now */
    upd_view_make(&s, &in, &v);
    CHECK(v.key_on[UPV_INSTALL]);

    /* the ends */
    base();
    s.op = UPR_INSTALL;
    s.result = 0;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "Installed"));
    s.op = UPR_ROLLBACK;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "Back to the kept version"));
}

static void test_radio(void)
{
    /* keyed, Transmit ON, low battery: nothing that writes the card */
    for (int c = 0; c < 3; c++) {
        base();
        offer(0);
        in.keyed = c == 0;
        in.tx_on = c == 1;
        in.battery_ok = c != 2;
        upd_view_make(&s, &in, &v);
        CHECK(!v.key_on[UPV_GET] && !v.key_on[UPV_INSTALL] && !v.key_on[UPV_BACK]);
        CHECK(v.key_on[UPV_CHECK]);     /* a check writes nothing */
        CHECK(has(v.hint, c == 2 ? "Battery low" : "Transmit is ON"));
        s.downloaded = 1;
        upd_view_make(&s, &in, &v);
        CHECK(!v.key_on[UPV_INSTALL]);
    }
    /* no Wi-Fi */
    base();
    offer(0);
    in.wifi_joined = 0;
    upd_view_make(&s, &in, &v);
    CHECK(!v.key_on[UPV_CHECK] && !v.key_on[UPV_GET]);
    CHECK(has(v.hint, "WLAN Set"));
    /* no release key in the build */
    base();
    in.keys = 0;
    upd_view_make(&s, &in, &v);
    for (int k = 0; k < UPV_KEYS; k++)
        CHECK(!v.key_on[k]);
    CHECK(has(v.hint, "no release key"));
    /* this start's recovery */
    base();
    s.mended = 1;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.hint, "mended"));
    s.start_err = UPD_E_CARD;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.hint, "could not be mended (-42)"));
    /* nothing read: no word of an update that may never have been */
    s.unread = 1;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.hint, "card could not be read at this start (-42)"));
    CHECK(!has(v.hint, "update"));
    s.unread = 0;
    s.start_err = 0;
    /* a mended update of which a file may be left: that, not "mended" alone */
    s.mixed = 1;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.hint, "may have left a newer app"));
    CHECK(has(v.hint, "INSTALL again"));
    s.mixed = 0;
    /* a new version that kept failing, and no way back: said, with why */
    s.mended = 0;
    s.trial_err = -30;
    upd_view_make(&s, &in, &v);
    CHECK(has(v.hint, "kept failing"));
    CHECK(has(v.hint, "could not be put back (-30)"));
}

/* every failure has its own words, and none is a bare "failed" */
static void test_failures(void)
{
    static const struct { int result, reason, net, http, card; const char *want; } cases[] = {
        { UPD_E_FETCH, 0, UPN_NO_WIFI, 0, 0, "No manifest: Wi-Fi is not joined" },
        { UPD_E_FETCH, 0, UPN_HTTP, 404, 0, "No manifest: the server refused the request (HTTP 404)" },
        { UPD_E_FETCH, 0, UPN_BUSY, 0, 0, "in use by another page" },
        { UPD_E_FETCH, 0, UPN_NO_HOST, 0, 0, "DNS" },
        { UPD_E_FETCH, 0, UPN_TLS, 0, 0, "secure connection" },
        { UPD_E_FETCH, 0, UPN_TIMEOUT, 0, 0, "no answer in time" },
        { UPD_E_FETCH, 0, UPN_REDIRECT, 0, 0, "another site" },
        { UPD_E_FETCH, 0, UPN_TOO_BIG, 0, 0, "too long" },
        { UPD_E_FETCH, 0, 0, 0, 0, "No manifest: no reason given" },
        { -22, 0, 0, 0, 0, "not signed by ShackBox's release key" },
        { -21, 0, 0, 0, 0, "not signed by ShackBox's release key" },
        { -24, 0, 0, 0, 0, "not valid (-24)" },
        { -3, 0, 0, 0, 0, "use a card reader" },
        { -6, 0, 0, 0, 0, "battery is low" },
        { -7, 0, 0, 0, 0, "turn Transmit OFF" },
        { -8, 0, 0, 0, 0, "Nothing to go back to" },
        { -30, 0, 0, 0, 0, "a kept file is missing" },
        { UPD_E_FULL, 0, 0, 0, 0, "Not enough room" },
        { UPD_E_RECOVER, 0, 0, 0, 0, "restart the radio to mend it" },
        { UPD_E_NOMEM, 0, 0, 0, 0, "Not enough memory" },
        { UPD_E_CARD, 0, 0, 0, -5, "Card error -5" },
        { UPD_E_BROKEN, 0, 0, 0, 0, "restart to try again; if it stays, use a card reader" },
        { UPD_E_FAILED, 1, 0, 0, 0, "did not match the signed manifest" },
        { UPD_E_FAILED, 2, 0, 0, 0, "longer than the manifest" },
        { UPD_E_FAILED, 3, UPN_LOST, 0, 0, "cut (the connection was lost)" },
        { UPD_E_FAILED, 3, UPN_NO_WIFI, 0, 0, "cut (Wi-Fi is not joined)" },
        { UPD_E_FAILED, 3, UPN_SHORT, 0, 0, "cut (the download was cut short)" },
        { UPD_E_FAILED, 3, 0, 0, -9, "card error -9" },
        { UPD_E_FAILED, 4, 0, 0, 0, "battery got low" },
        { UPD_E_FAILED, 5, 0, 0, 0, "Transmit came ON" },
        { UPD_E_FAILED, 6, 0, 0, -4, "card error -4" },
        { UPD_E_FAILED, 7, 0, 0, 0, "old version is kept" },
        { -9, 0, 0, 0, 0, "Stopped (-9)" },
    };

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        base();
        s.op = UPR_GET;
        s.result = cases[i].result;
        s.reason = cases[i].reason;
        s.net_err = cases[i].net;
        s.http = cases[i].http;
        s.card_err = cases[i].card;
        upd_view_make(&s, &in, &v);
        if (!has(v.status, cases[i].want))
            printf("test_upd_view: case %u: \"%s\", want \"%s\"\n", i, v.status, cases[i].want);
        CHECK(has(v.status, cases[i].want));
        CHECK(v.status_bad);
        CHECK(strcmp(v.status, "failed") && strcmp(v.status, "Failed"));
        CHECK(strlen(v.status) > 15);
    }
}

/* the module's code on the line: what a photo of the page tells us */
static void test_code(void)
{
    base();
    s.op = UPR_CHECK;
    s.result = UPD_E_FETCH;
    s.net_err = UPN_REFUSED;
    s.net_code = -111;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No manifest: this network does not reach shackbox.app: try a phone's hotspot (-111)");
    /* and the address it went to: one that is not shackbox.app's is a wrong DNS answer */
    s.net_addr = 0xB9C76C99;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No manifest: this network does not reach shackbox.app: try a phone's hotspot (-111, 185.199.108.153)");
    s.net_addr = 0xFFFFFFFF;                            /* the longest: nothing cut off */
    upd_view_make(&s, &in, &v);
    CHECK(has(v.status, "(-111, 255.255.255.255)"));
    s.net_err = UPN_TIMEOUT;                            /* no code of the module's: the address alone */
    s.net_code = 0;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No manifest: no answer in time (255.255.255.255)");
    s.net_err = UPN_REFUSED;
    s.net_addr = 0;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No manifest: this network does not reach shackbox.app: try a phone's hotspot");
}

/* the name not found (#297): what helps, whole, with the module's number */
static void test_no_host(void)
{
    base();
    s.op = UPR_CHECK;
    s.result = UPD_E_FETCH;
    s.net_err = UPN_NO_HOST;
    s.net_code = -6150;
    upd_view_make(&s, &in, &v);
    CHECK_STR(v.status, "No manifest: shackbox.app not found (DNS): try another network, or put its newest files on the card (-6150)");
}

int main(void)
{
    test_no_host();
    test_code();
    test_lines();
    test_radio();
    test_failures();
    return check_done("test_upd_view");
}
