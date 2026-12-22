/* Host check of the "who heard my call" C interface, the way the firmware
 * would use it (no network: the made-up answers below stand in for the
 * two sites'; nothing is sent anywhere). W1BAW is the call we queried for;
 * the receiver calls and grids are invented.
 *   make -C crates/shackbox-ffi/c test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_heard.h"

#define FAIL(...) do { printf("FAIL heard: " __VA_ARGS__); printf("\n"); return 1; } while (0)

static int has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

int main(void)
{
    if (sbx_heard_max_call() != 12) FAIL("max_call");
    if (strcmp(sbx_heard_wspr_host(), "db1.wspr.live")) FAIL("wspr host");
    if (strcmp(sbx_heard_psk_host(), "retrieve.pskreporter.info")) FAIL("psk host");

    /* wspr.live query: only our call, upper-cased, inside the SQL literal. */
    char q[400];
    int n = sbx_heard_wspr_query((const uint8_t *)"w1baw", 5, 6, 100, (uint8_t *)q, sizeof q);
    if (n <= 0) FAIL("wspr query %d", n);
    q[n] = 0;
    if (!has(q, "/?query=")) FAIL("wspr target");
    if (!has(q, "W1BAW")) FAIL("wspr call missing");
    if (has(q, "w1baw")) FAIL("wspr call not upcased");
    if (!has(q, "JSONEachRow")) FAIL("wspr format");

    if (sbx_heard_wspr_query((const uint8_t *)"W1BAW'x", 7, 6, 100, (uint8_t *)q, sizeof q) != SBX_HEARD_BAD_CALL)
        FAIL("wspr bad call accepted");
    if (sbx_heard_wspr_query((const uint8_t *)"W1BAW", 5, 0, 100, (uint8_t *)q, sizeof q) != SBX_HEARD_BAD_RANGE)
        FAIL("wspr bad hours");
    char tiny[8];
    if (sbx_heard_wspr_query((const uint8_t *)"W1BAW", 5, 6, 100, (uint8_t *)tiny, sizeof tiny) != SBX_HEARD_TOO_SMALL)
        FAIL("wspr small buf");

    /* PSKReporter query. */
    n = sbx_heard_psk_query((const uint8_t *)"W1BAW", 5, 3600, 50,
                            (const uint8_t *)"sb@example", 10, (uint8_t *)q, sizeof q);
    if (n <= 0) FAIL("psk query %d", n);
    q[n] = 0;
    if (!has(q, "senderCallsign=W1BAW")) FAIL("psk call");
    if (!has(q, "flowStartSeconds=-3600")) FAIL("psk window");
    if (!has(q, "appcontact=")) FAIL("psk appcontact");
    /* NULL appcontact is allowed. */
    n = sbx_heard_psk_query((const uint8_t *)"W1BAW", 5, 3600, 50, NULL, 0, (uint8_t *)q, sizeof q);
    if (n <= 0) FAIL("psk no-contact %d", n);

    /* Pacing: PSKReporter's five minutes. */
    if (sbx_heard_psk_min_interval_s() != 300) FAIL("psk interval");
    if (sbx_heard_due(1000, 1000, 300) != 0) FAIL("psk due too soon");
    if (sbx_heard_due(1000, 1299, 300) != 0) FAIL("psk due at 299");
    if (sbx_heard_wait_s(1000, 1299, 300) != 1) FAIL("psk wait");
    if (sbx_heard_due(1000, 1300, 300) != 1) FAIL("psk not due at 300");

    /* Parse a made-up wspr.live answer: newest first, bad grid dropped. */
    const char *wbody =
        "{\"t\":1766412000,\"rx_sign\":\"K1ABC\",\"rx_loc\":\"FN42\",\"snr\":-12,\"band\":14,\"frequency\":14097100}\n"
        "{\"t\":1766412120,\"rx_sign\":\"DL1XYZ\",\"rx_loc\":\"JO31\",\"snr\":-18,\"band\":14,\"frequency\":14097102}\n"
        "{\"t\":1766412060,\"rx_sign\":\"BADGRID\",\"rx_loc\":\"ZZ99\",\"snr\":-1,\"band\":14,\"frequency\":1}\n";
    sbx_heard_spot spots[8];
    int m = sbx_heard_parse_wspr((const uint8_t *)wbody, (uint32_t)strlen(wbody),
                                 42375000, -71050000, 1766413000, 0, spots, 8);
    if (m != 2) FAIL("wspr parsed %d", m);
    if (spots[0].time_utc != 1766412120) FAIL("wspr order");
    if (strcmp(spots[0].call, "DL1XYZ")) FAIL("wspr call %s", spots[0].call);
    if (spots[0].snr_db != -18 || !spots[0].has_snr) FAIL("wspr snr");
    if (spots[0].source != SBX_HEARD_SRC_WSPR_LIVE) FAIL("wspr source");
    if (spots[0].dist_m == 0) FAIL("wspr distance");
    if (spots[0].bearing_deg >= 360) FAIL("wspr bearing");

    /* Age-out: with a 1 hour window and now far ahead, both drop. */
    m = sbx_heard_parse_wspr((const uint8_t *)wbody, (uint32_t)strlen(wbody),
                             0, 0, 1766412120 + 7200, 3600, spots, 8);
    if (m != 0) FAIL("wspr age-out %d", m);

    /* Parse a made-up PSKReporter answer. */
    const char *pbody =
        "<receptionReports>"
        "<receptionReport receiverCallsign=\"K1ABC\" receiverLocator=\"FN42\" senderCallsign=\"W1BAW\""
        " frequency=\"14074000\" flowStartSeconds=\"1766412000\" mode=\"FT8\" sNR=\"-3\"/>"
        "<receptionReport receiverCallsign=\"DL1XYZ\" receiverLocator=\"JO31\" senderCallsign=\"W1BAW\""
        " frequency=\"14074500\" flowStartSeconds=\"1766412300\" mode=\"FT8\" sNR=\"-15\"/>"
        "</receptionReports>";
    m = sbx_heard_parse_psk((const uint8_t *)pbody, (uint32_t)strlen(pbody),
                            42375000, -71050000, 1766413000, 0, spots, 8);
    if (m != 2) FAIL("psk parsed %d", m);
    if (spots[0].time_utc != 1766412300) FAIL("psk order");
    if (strcmp(spots[0].call, "DL1XYZ")) FAIL("psk call %s", spots[0].call);
    if (spots[0].source != SBX_HEARD_SRC_PSKREPORTER) FAIL("psk source");

    /* Garbage in, no crash, no spots. */
    m = sbx_heard_parse_psk((const uint8_t *)"\x00\xff<<<garbage", 13, 0, 0, 0, 0, spots, 8);
    if (m < 0) FAIL("psk garbage error %d", m);
    m = sbx_heard_parse_wspr((const uint8_t *)"not json\n{", 10, 0, 0, 0, 0, spots, 8);
    if (m < 0) FAIL("wspr garbage error %d", m);

    /* NULL arguments are refused, not crashed. */
    if (sbx_heard_parse_wspr(NULL, 10, 0, 0, 0, 0, spots, 8) != SBX_HEARD_BAD_ARG) FAIL("null body");

    printf("ok heard\n");
    return 0;
}
