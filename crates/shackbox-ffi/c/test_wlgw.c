/* Host check of the gateway list's C interface the way the firmware
 * would use it: a made-up GatewayStatus answer (invented calls, places
 * and frequencies) downloaded in small pieces into a RAM "card file",
 * then searched nearest-first; a damaged file and an API error refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_wlgw.h"

static const char ANSWER[] =
    "{\"Gateways\":["
    "{\"Callsign\":\"N0FAR\",\"Latitude\":45.0,\"Longitude\":-75.0,"
    "\"Timestamp\":\"\\/Date(1797000000000)\\/\",\"GatewayChannels\":["
    "{\"SupportedModes\":\"ARDOP 2000\",\"Mode\":43,\"Gridsquare\":\"FN25\",\"Frequency\":3591500,"
    "\"OperatingHours\":\"00-23\",\"ServiceCode\":\"PUBLIC\"}]},"
    "{\"Callsign\":\"N0GATE-10\",\"Latitude\":41.6,\"Longitude\":-71.4,"
    "\"Timestamp\":\"\\/Date(1797000000000)\\/\",\"GatewayChannels\":["
    "{\"SupportedModes\":\"Packet 1200\",\"Mode\":0,\"Gridsquare\":\"FN41ho\",\"Frequency\":145050000,"
    "\"OperatingHours\":\"06-22\",\"ServiceCode\":\"PUBLIC\"},"
    "{\"SupportedModes\":\"VARA 2750\",\"Mode\":54,\"Gridsquare\":\"FN41ho\",\"Frequency\":14108500,"
    "\"ServiceCode\":\"PUBLIC\"}]},"
    "{\"Callsign\":\"N0MERC\",\"Latitude\":50.0,\"Longitude\":-80.0,\"GatewayChannels\":["
    "{\"SupportedModes\":\"VARA 2300\",\"Frequency\":7103500,\"ServiceCode\":\"MERCURY\"}]}"
    "],\"ResponseStatus\":{}}";

static uint8_t file[4096];
static int flen;

static void emit(void *ctx, const uint8_t *rec, int len)
{
    int *count = ctx;
    if (len != SBX_WLGW_RECORD_LEN || flen + len > (int)sizeof file) return;
    memcpy(file + flen, rec, (size_t)len);
    flen += len;
    (*count)++;
}

static int search(const uint8_t *f, int n, uint32_t band_mask, uint32_t family_mask)
{
    if (sbx_wlgw_query_begin(415000000, -715000000, 0, band_mask, family_mask, 0, 0, 0)) return -100;
    for (int i = 0; i < n; i += 19) {
        int k = n - i < 19 ? n - i : 19;
        if (sbx_wlgw_query_feed(f + i, k)) break;
    }
    return sbx_wlgw_query_finish(NULL, NULL);
}

#define CHECK(c, code) do { if (!(c)) { printf("FAIL wlgw %d: %s\n", code, #c); return code; } } while (0)

int main(void)
{
    int emitted = 0, gws = -1, dropped = -1;
    flen = SBX_WLGW_HEADER_LEN;   /* room for the header */
    sbx_wlgw_import_begin();
    int n = (int)strlen(ANSWER);
    for (int i = 0; i < n; i += 13) {
        int k = n - i < 13 ? n - i : 13;
        CHECK(sbx_wlgw_import_feed((const uint8_t *)ANSWER + i, k, emit, &emitted) >= 0, 1);
    }
    CHECK(sbx_wlgw_import_finish(1797003600u, file, &gws, &dropped) == 4, 2);
    CHECK(emitted == 4 && gws == 3 && dropped == 0, 3);
    CHECK(flen == SBX_WLGW_HEADER_LEN + 4 * SBX_WLGW_RECORD_LEN, 4);
    CHECK(memcmp(file, "SBXWLGW1", 8) == 0, 5);

    /* everything, nearest first */
    uint32_t fetched = 0; int total = 0;
    CHECK(sbx_wlgw_query_begin(415000000, -715000000, 0, 0, 0, 0, 0, 1) == 0, 10);
    CHECK(sbx_wlgw_query_feed(file, flen) == 0, 11);
    CHECK(sbx_wlgw_query_finish(&fetched, &total) == 4, 12);
    CHECK(fetched == 1797003600u && total == 4, 13);
    struct sbx_wlgw g;
    CHECK(sbx_wlgw_get(0, &g) == 0, 14);
    CHECK(strcmp(g.call, "N0GATE-10") == 0 && g.family == SBX_WLGW_PACKET, 15);
    CHECK(g.dial_hz == 145050000u && g.hour_from == 6 && g.hour_to == 22, 16);
    CHECK(g.dist_m > 13000 && g.dist_m < 15000 && g.bearing > 30 && g.bearing < 60, 17);
    CHECK(strcmp(g.grid, "FN41ho") == 0 && (g.flags & SBX_WLGW_F_PUBLIC), 18);
    CHECK(sbx_wlgw_get(1, &g) == 0 && g.family == SBX_WLGW_VARA_HF && g.param == 2750, 19);
    CHECK(g.dial_hz == 14107000u && g.hour_from == -1, 20);
    CHECK(sbx_wlgw_get(2, &g) == 0 && strcmp(g.call, "N0FAR") == 0, 21);
    CHECK(g.dial_hz == 3590000u && g.dist_m > 400000, 22);
    CHECK(strcmp(g.modem, "ARDOP") == 0, 23);
    CHECK(sbx_wlgw_get(3, &g) == 0 && g.family == SBX_WLGW_OTHER && strcmp(g.modem, "MERCURY") == 0, 24);
    CHECK(g.dial_hz == 7102000u && (g.flags & SBX_WLGW_F_PUBLIC) && g.param == 2300, 25);
    CHECK(sbx_wlgw_get(4, &g) == -1, 26);
    char m[SBX_WLGW_MODEM];
    CHECK(sbx_wlgw_query_other(0, m, sizeof m) == 7 && strcmp(m, "MERCURY") == 0, 27);
    CHECK(sbx_wlgw_query_other(1, m, sizeof m) == -1 && sbx_wlgw_query_other(-1, m, sizeof m) == -1, 28);

    /* filters */
    CHECK(search(file, flen, SBX_WLGW_BAND_80M | SBX_WLGW_BAND_20M, 0) == 2, 30);
    CHECK(search(file, flen, 0, 1u << SBX_WLGW_ARDOP) == 1, 31);
    CHECK(sbx_wlgw_get(0, &g) == 0 && strcmp(g.call, "N0FAR") == 0, 32);

    CHECK(sbx_wlgw_query_begin(415000000, -715000000, 0, 0, 0, 0, 0, 1) == 0, 33);
    CHECK(sbx_wlgw_query_modem("\n") == -1 && sbx_wlgw_query_modem("Mercury") == 0, 34);
    CHECK(sbx_wlgw_query_feed(file, flen) == 0 && sbx_wlgw_query_finish(NULL, NULL) == 1, 35);
    CHECK(sbx_wlgw_get(0, &g) == 0 && strcmp(g.call, "N0MERC") == 0, 36);

    /* a damaged card file keeps nothing */
    file[SBX_WLGW_HEADER_LEN + 20] ^= 1;
    CHECK(search(file, flen, 0, 0) == -3, 40);
    CHECK(sbx_wlgw_get(0, &g) == -1, 41);
    file[SBX_WLGW_HEADER_LEN + 20] ^= 1;
    CHECK(search(file, flen - 1, 0, 0) == -1, 42);
    file[3] ^= 1;
    CHECK(search(file, flen, 0, 0) == -2, 43);
    file[3] ^= 1;
    CHECK(search(file, flen, 0, 0) == 4, 44);

    /* the API's own error */
    const char *err = "{\"ResponseStatus\":{\"ErrorCode\":\"Unauthorized\",\"Message\":\"Invalid key\"}}";
    sbx_wlgw_import_begin();
    CHECK(sbx_wlgw_import_feed((const uint8_t *)err, (int)strlen(err), emit, &emitted) == 0, 50);
    uint8_t h[SBX_WLGW_HEADER_LEN];
    CHECK(sbx_wlgw_import_finish(0, h, NULL, NULL) == -3, 51);
    char t[100];
    CHECK(sbx_wlgw_api_error(t, sizeof t) > 0 && strcmp(t, "Unauthorized: Invalid key") == 0, 52);
    sbx_wlgw_import_begin();
    CHECK(sbx_wlgw_import_feed((const uint8_t *)"<html>", 6, emit, &emitted) == -1, 53);

    /* catalog request body */
    uint8_t body[32];
    CHECK(sbx_wlgw_catalog_body(SBX_WLGW_PUB_PACTOR, body, sizeof body) == 12, 60);
    CHECK(memcmp(body, "PUB_PACTOR\r\n", 12) == 0, 61);
    CHECK(sbx_wlgw_catalog_body("pub pactor", body, sizeof body) == -1, 62);
    CHECK(sbx_wlgw_catalog_body(SBX_WLGW_PUB_PACTOR, body, 5) == -2, 63);

    printf("wlgw ok\n");
    return 0;
}
