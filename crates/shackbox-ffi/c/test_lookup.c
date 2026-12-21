/* Host test of the online-lookup C interface. Made-up answers only (calls
 * N0CALL/K1ABC, invented names and places); no network. */
#include "shackbox_lookup.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char QRZ_LOGIN[] =
    "<?xml version=\"1.0\" ?>\n<QRZDatabase version=\"1.34\">\n<Session>\n"
    "<Key>0a1b2c3d4e5f</Key>\n<Count>3</Count>\n<SubExp>non-subscriber</SubExp>\n"
    "<Message>A subscription is required to access the complete record.</Message>\n"
    "</Session>\n</QRZDatabase>\n";
static const char QRZ_BAD[] =
    "<QRZDatabase><Session><Error>Username/password incorrect</Error></Session></QRZDatabase>";
static const char QRZ_REC[] =
    "<QRZDatabase><Callsign><call>K1ABC</call><fname>Pat</fname><name>Example</name>"
    "<addr1>1 Made Up Lane</addr1><addr2>Testville</addr2><state>CT</state>"
    "<country>United States</country><lat>41.5</lat><lon>-72.5</lon><grid>FN31ml</grid>"
    "<dxcc>291</dxcc><cqzone>5</cqzone><ituzone>8</ituzone></Callsign>"
    "<Session><Key>0a1b2c3d4e5f</Key></Session></QRZDatabase>";
static const char QRZ_TIMEOUT[] =
    "<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>";
static const char HQ_LOGIN[] =
    "<?xml version=\"1.0\"?><HamQTH version=\"2.8\" xmlns=\"https://www.hamqth.com\">"
    "<session><session_id>5f4e3d2c1b0a</session_id></session></HamQTH>";
static const char HQ_REC[] =
    "<HamQTH version=\"2.8\"><search><callsign>n0call</callsign><nick>Sam</nick>"
    "<qth>Madeup Springs</qth><country>United States</country><adif>291</adif>"
    "<grid>EN10ab</grid><latitude>40.5</latitude><longitude>-99.5</longitude></search></HamQTH>";
static const char RID[] =
    "{\"count\":1,\"results\":[{\"callsign\":\"K1ABC\",\"city\":\"Testville\",\"country\":\"United States\","
    "\"fname\":\"Pat\",\"id\":3100001,\"state\":\"Connecticut\",\"surname\":\"Example\"}]}";
static const char LOC[] =
    "{\"command\":\"get\",\"result\":\"ok\",\"what\":\"loc\",\"found\":1,\"entries\":[{\"name\":\"N0CALL-9\","
    "\"time\":\"1798000000\",\"lasttime\":\"1798000060\",\"lat\":\"41.25\",\"lng\":\"-72.75\",\"course\":\"90\","
    "\"speed\":\"12.5\",\"symbol\":\"\\/>\",\"comment\":\"made up\"}]}";
static const char WX[] =
    "{\"result\":\"ok\",\"found\":1,\"what\":\"wx\",\"entries\":[{\"name\":\"K1ABC-13\",\"time\":\"1798000100\","
    "\"temp\":\"-2.5\",\"humidity\":\"81\",\"wind_speed\":\"3.6\"}]}";
static const char APRS_BADKEY[] =
    "{\"command\":\"get\",\"result\":\"fail\",\"description\":\"authentication failed: wrong API key\"}";

#define B(s) (const uint8_t *)(s), (uint32_t)(sizeof(s) - 1)

int main(void)
{
    char p[256], r[256], key[64], msg[128];
    struct sbx_lookup_rec rec, back;
    int n;

    /* hosts and agent */
    CHECK(!strcmp(sbx_lookup_host(SBX_LOOKUP_QRZ), "xmldata.qrz.com"));
    CHECK(!strcmp(sbx_lookup_host(SBX_LOOKUP_APRSFI), "api.aprs.fi"));
    CHECK(!strcmp(sbx_lookup_host(7), ""));
    CHECK(!strncmp(sbx_lookup_user_agent(), "ShackBox/", 9));
    CHECK(strchr(sbx_lookup_user_agent(), '@') == NULL);

    /* paths, and the redacted copy hides the secret */
    n = sbx_lookup_login_path(SBX_LOOKUP_QRZ, "N0CALL", "made&up", p, sizeof p);
    CHECK(n > 0 && (size_t)n == strlen(p));
    CHECK(!strcmp(p, "/xml/current/?username=N0CALL;password=made%26up;agent=ShackBox"));
    CHECK(sbx_lookup_redact(SBX_LOOKUP_QRZ, p, r, sizeof r) > 0);
    CHECK(!strcmp(r, "/xml/current/?username=N0CALL;password=***;agent=ShackBox"));
    CHECK(strstr(r, "made") == NULL);
    CHECK(sbx_lookup_login_path(SBX_LOOKUP_APRSFI, "N0CALL", "x", p, sizeof p) == SBX_LOOKUP_B_NOT_OFFERED);
    CHECK(sbx_lookup_login_path(SBX_LOOKUP_QRZ, "N0CALL", "", p, sizeof p) == SBX_LOOKUP_B_BAD_ARGUMENT);
    CHECK(sbx_lookup_login_path(SBX_LOOKUP_QRZ, "N0CALL", "secretpw", p, 20) == SBX_LOOKUP_B_TOO_LONG);
    CHECK(p[0] == 0 && memchr(p, 's', 20) == NULL);
    n = sbx_lookup_call_path(SBX_LOOKUP_HAMQTH, "5f4e3d", "n0call", p, sizeof p);
    CHECK(n > 0 && !strcmp(p, "/xml.php?id=5f4e3d&callsign=N0CALL&prg=ShackBox"));
    sbx_lookup_redact(SBX_LOOKUP_HAMQTH, p, r, sizeof r);
    CHECK(!strcmp(r, "/xml.php?id=***&callsign=N0CALL&prg=ShackBox"));
    n = sbx_lookup_call_path(SBX_LOOKUP_APRSFI, "12345.abc", "N0CALL-9", p, sizeof p);
    CHECK(n > 0 && !strcmp(p, "/api/get?name=N0CALL-9&what=loc&apikey=12345.abc&format=json"));
    n = sbx_lookup_wx_path("12345.abc", "K1ABC-13", p, sizeof p);
    CHECK(n > 0 && strstr(p, "what=wx") != NULL);
    n = sbx_lookup_call_path(SBX_LOOKUP_RADIOID, NULL, "K1ABC", p, sizeof p);
    CHECK(n > 0 && !strcmp(p, "/api/dmr/user/?callsign=K1ABC"));
    n = sbx_lookup_id_path(3100001, p, sizeof p);
    CHECK(n > 0 && !strcmp(p, "/api/dmr/user/?id=3100001"));
    CHECK(sbx_lookup_id_path(0, p, sizeof p) == SBX_LOOKUP_B_BAD_ARGUMENT);
    CHECK(sbx_lookup_call_path(SBX_LOOKUP_QRZ, NULL, "K1ABC", p, sizeof p) == SBX_LOOKUP_B_BAD_ARGUMENT);
    CHECK(sbx_lookup_call_path(SBX_LOOKUP_QRZ, "k", "K1ABC&x=1", p, sizeof p) == SBX_LOOKUP_B_BAD_ARGUMENT);

    /* sessions */
    CHECK(sbx_lookup_parse_session(SBX_LOOKUP_QRZ, B(QRZ_LOGIN), key, sizeof key, msg, sizeof msg) == 0);
    CHECK(!strcmp(key, "0a1b2c3d4e5f"));
    CHECK(!strncmp(msg, "A subscription", 14));
    CHECK(sbx_lookup_parse_session(SBX_LOOKUP_QRZ, B(QRZ_BAD), key, sizeof key, msg, sizeof msg) == SBX_LOOKUP_E_BAD_LOGIN);
    CHECK(key[0] == 0 && !strcmp(msg, "Username/password incorrect"));
    CHECK(sbx_lookup_parse_session(SBX_LOOKUP_HAMQTH, B(HQ_LOGIN), key, sizeof key, NULL, 0) == 0);
    CHECK(!strcmp(key, "5f4e3d2c1b0a"));
    CHECK(sbx_lookup_parse_session(SBX_LOOKUP_HAMQTH, B(HQ_LOGIN), key, 4, NULL, 0) == SBX_LOOKUP_E_MALFORMED);

    /* records */
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_QRZ, B(QRZ_REC), 1798000000u, &rec) == 0);
    CHECK(!strcmp(rec.call, "K1ABC") && !strcmp(rec.name, "Pat Example") && !strcmp(rec.qth, "Testville"));
    CHECK(rec.has_pos && rec.lat_e6 == 41500000 && rec.lon_e6 == -72500000);
    CHECK(rec.dxcc == 291 && rec.cq == 5 && rec.itu == 8 && rec.source == SBX_LOOKUP_QRZ);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_QRZ, B(QRZ_TIMEOUT), 0, &rec) == SBX_LOOKUP_E_SESSION);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_HAMQTH, B(HQ_REC), 5, &rec) == 0);
    CHECK(!strcmp(rec.call, "N0CALL") && !strcmp(rec.grid, "EN10ab") && rec.fetched == 5);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_RADIOID, B(RID), 5, &rec) == 0);
    CHECK(rec.dmr_id == 3100001 && !strcmp(rec.name, "Pat Example") && !rec.has_pos);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_APRSFI, B(LOC), 5, &rec) == 0);
    CHECK(!strcmp(rec.call, "N0CALL-9") && rec.lat_e6 == 41250000);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_APRSFI, B(APRS_BADKEY), 5, &rec) == SBX_LOOKUP_E_BAD_LOGIN);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_QRZ, (const uint8_t *)"", 0, 5, &rec) == SBX_LOOKUP_E_MALFORMED);

    struct sbx_lookup_aprs a;
    CHECK(sbx_lookup_parse_aprs_loc(B(LOC), &a) == 0);
    CHECK(a.course == 90 && a.speed_kmh_x10 == 125 && !a.has_alt && !strcmp(a.symbol, "/>"));
    CHECK(a.time == 1798000000u && a.lasttime == 1798000060u && !strcmp(a.comment, "made up"));
    struct sbx_lookup_wx w;
    CHECK(sbx_lookup_parse_aprs_wx(B(WX), &w) == 0);
    CHECK(w.temp_c_x10 == -25 && w.humidity_pct == 81 && w.wind_ms_x10 == 36);
    CHECK(w.have == (SBX_LOOKUP_WX_TEMP | SBX_LOOKUP_WX_HUMIDITY | SBX_LOOKUP_WX_WIND));
    CHECK(!strcmp(sbx_lookup_aprsfi_credit(), "Data: aprs.fi (https://aprs.fi/)"));

    /* the rules' state in lent memory at an odd address; refused until made */
    uint32_t need = sbx_lookup_work_size();
    unsigned char *mem = malloc(need + 1);
    if (!mem) {
        printf("test_lookup: no memory\n");
        return 1;
    }
    void *lw = mem + 1;
    CHECK(sbx_lookup_work_init(NULL, need) == -1);
    CHECK(sbx_lookup_work_init(lw, need - 1) == -2);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_RADIOID, NULL, 3100001, 1798000000u, 1, NULL, NULL) == SBX_LOOKUP_OFF);
    CHECK(sbx_lookup_work_init(lw, need) == 0);

    /* bulk CSV */
    static const char HDR[] = "RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY";
    static const char ROW[] = "3100002,n0call,Sam,\"Sample, Jr\",Madeup Springs,Nebraska,United States";
    CHECK(sbx_lookup_csv_row_in(lw, B(ROW), &rec) == -1); /* no header yet */
    CHECK(sbx_lookup_csv_header_in(lw, B(HDR)) == 0);
    CHECK(sbx_lookup_csv_row_in(lw, B(ROW), &rec) == 0);
    CHECK(rec.dmr_id == 3100002 && !strcmp(rec.call, "N0CALL") && !strcmp(rec.name, "Sam Sample, Jr"));
    CHECK(sbx_lookup_csv_row_in(lw, B("x,y"), &rec) == -1);

    /* cache */
    uint8_t file[3 * SBX_LOOKUP_CACHE_LEN];
    memset(file, 0, sizeof file);
    CHECK(sbx_lookup_parse_call(SBX_LOOKUP_QRZ, B(QRZ_REC), 1798000000u, &rec) == 0);
    CHECK(sbx_lookup_cache_slot(file, sizeof file, 3, SBX_LOOKUP_QRZ, "K1ABC") == 0);
    CHECK(sbx_lookup_cache_pack(&rec, file, SBX_LOOKUP_CACHE_LEN) == SBX_LOOKUP_CACHE_LEN);
    CHECK(sbx_lookup_cache_pack(&rec, file, 10) == -1);
    CHECK(sbx_lookup_cache_unpack(file, SBX_LOOKUP_CACHE_LEN, &back) == 0);
    CHECK(!memcmp(&back, &rec, sizeof rec));
    CHECK(sbx_lookup_cache_find(file, sizeof file, SBX_LOOKUP_QRZ, "k1abc", &back) == 0);
    CHECK(sbx_lookup_cache_find(file, sizeof file, SBX_LOOKUP_HAMQTH, "K1ABC", &back) == -1);
    CHECK(sbx_lookup_cache_slot(file, sizeof file, 3, SBX_LOOKUP_QRZ, "K1ABC") == 0);
    CHECK(sbx_lookup_cache_slot(file, sizeof file, 3, SBX_LOOKUP_QRZ, "N0CALL") == 1);
    CHECK(sbx_lookup_cache_fresh(&rec, 1798000000u + 86400));
    CHECK(!sbx_lookup_cache_fresh(&rec, 1798000000u + 31 * 86400));
    file[60] ^= 1;
    CHECK(sbx_lookup_cache_unpack(file, SBX_LOOKUP_CACHE_LEN, &back) == -1);
    /* the street address in the answer never reaches the record */
    CHECK(memmem(&rec, sizeof rec, "Made Up Lane", 12) == NULL);

    /* rules */
    uint32_t wait;
    const uint32_t t = 1798000000u;
    sbx_lookup_reset_in(lw);
    sbx_lookup_heard_call_in(lw, "K1ABC", t);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t, 1, NULL, &wait) == SBX_LOOKUP_OFF);
    sbx_lookup_configure_in(lw, SBX_LOOKUP_QRZ, 1, 0);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t, 1, NULL, &wait) == SBX_LOOKUP_NO_LOGIN);
    sbx_lookup_configure_in(lw, SBX_LOOKUP_QRZ, 1, 1);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t, 0, NULL, &wait) == SBX_LOOKUP_NO_TLS);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "N0CALL", 0, t, 1, NULL, &wait) == SBX_LOOKUP_NOT_HEARD);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t, 1, NULL, &wait) == SBX_LOOKUP_GO);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t + 100, 1, &rec, &wait) == SBX_LOOKUP_FRESH);
    sbx_lookup_sent_in(lw, SBX_LOOKUP_QRZ, t);
    sbx_lookup_done_in(lw, SBX_LOOKUP_QRZ, 0, t);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t + 5, 1, NULL, &wait) == SBX_LOOKUP_WAIT && wait == 25);
    sbx_lookup_done_in(lw, SBX_LOOKUP_QRZ, 1, t + 30);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t + 40, 1, NULL, &wait) == SBX_LOOKUP_GO && wait == 0);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_QRZ, "K1ABC", 0, t + 601, 1, NULL, &wait) == SBX_LOOKUP_NOT_HEARD);
    sbx_lookup_configure_in(lw, SBX_LOOKUP_RADIOID, 1, 0);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_RADIOID, NULL, 3100001, t, 1, NULL, NULL) == SBX_LOOKUP_NOT_HEARD);
    sbx_lookup_heard_id_in(lw, 3100001, t);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_RADIOID, NULL, 3100001, t, 1, NULL, NULL) == SBX_LOOKUP_GO);
    CHECK(!strcmp(sbx_lookup_decision_text(SBX_LOOKUP_NOT_HEARD), "only stations heard are looked up"));
    CHECK(!strcmp(sbx_lookup_decision_text(99), "?"));
    sbx_lookup_work_done(lw);
    CHECK(sbx_lookup_check_in(lw, SBX_LOOKUP_RADIOID, NULL, 3100001, t, 1, NULL, NULL) == SBX_LOOKUP_OFF);
    free(mem);

    if (fails) {
        printf("test_lookup: %d of %d failed\n", fails, checks);
        return 1;
    }
    printf("test_lookup: ok (%d checks)\n", checks);
    return 0;
}
