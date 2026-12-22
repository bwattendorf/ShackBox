/* Host check of the award and log-sync C interfaces the way the firmware
 * would call them: a prefix table and a tracker in malloc'd memory (odd
 * offsets, so alignment is exercised), contacts in C structs and as ADIF,
 * counts, needed lists, the "new one?" check; then an export since a
 * marker, a LoTW report through the callback, upload bodies and their
 * redaction, and a pairing plus one authenticated frame each way. All
 * calls are made up (N0CALL and examples).
 *   make -C crates/shackbox-ffi/c test_awards && ./test_awards */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_awards.h"
#include "shackbox_logsync.h"

static int fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fail++; } } while (0)

static const char TABLE[] =
    "# test table (made up apart from the ADIF entity codes)\n"
    "E 291 NA 5 8 United States\n"
    "P K W N AA\n"
    "P W6@3,6\n"
    "E 6 NA 1 1 Alaska\n"
    "P KL KL7\n"
    "E 1 NA 5 9 Canada\n"
    "P VE VA\n"
    "E 223 EU 14 27 England\n"
    "P G M\n";

static sbx_award_qso q0(const char *call, uint32_t date, uint32_t time, const char *band, const char *mode)
{
    sbx_award_qso q;
    memset(&q, 0, sizeof q);
    q.call = call;
    q.date = date;
    q.time = time;
    q.band = band;
    q.mode = mode;
    return q;
}

static int qsls_seen;
static void on_qsl(void *ctx, const sbx_lotw_qsl *q)
{
    int *n = ctx;
    (*n)++;
    qsls_seen++;
    if (strcmp(q->call, "VE3AB") == 0) {
        CHECK(q->dxcc == 1 && q->cqz == 4 && strcmp(q->state, "ON") == 0);
        CHECK(sbx_logsync_lotw_match(q, "VE3AB", "20M", "FT4", NULL, 20261201, 104500) == 1);
        CHECK(sbx_logsync_lotw_match(q, "VE3AB", "20M", "FT8", NULL, 20261201, 94900) == 0);
        CHECK(sbx_logsync_lotw_match(q, "VE3AB", "40M", "FT8", NULL, 20261201, 102000) == 0);
    }
}

/* cty.csv layout, made-up content (not copied from the real file). */
static const char CTY[] =
    "K,United States,291,NA,5,8,37.5,91.7,5.0,K W N W6(3)[6] =N0CALL(4);\n"
    "VE,Canada,1,NA,5,9,44.4,78.8,5.0,VE VA =VE3XYZ<45/75>;\n"
    "*IG9,African Italy,248,AF,33,37,35.7,-12.7,-1.0,IG9;\n";

static int confirms, confirm_lotw;
static void on_confirm(void *ctx, const sbx_lotw_qsl *q, uint32_t how)
{
    (void)ctx;
    confirms++;
    if (how & SBX_QSL_LOTW)
        confirm_lotw++;
    if (strcmp(q->call, "VE3AB") == 0)
        CHECK(sbx_logsync_lotw_match(q, "VE3AB", "20M", "SSB", NULL, 20261201, 120500) == 1);
}

int main(void)
{
    /* ---- tracker and table in lent memory */
    uint32_t ws = sbx_awards_work_size();
    unsigned char *wm = malloc(ws + 7);
    void *w = wm + 3;
    CHECK(sbx_awards_work_init(w, ws - 1) == -2);
    CHECK(sbx_awards_work_init(w, ws) == 0);
    uint32_t ts = sbx_awards_table_size((const uint8_t *)TABLE, sizeof TABLE - 1);
    CHECK(ts > 0);
    unsigned char *tm = malloc(ts + 5);
    uint32_t line = 0;
    int kind = 0;
    CHECK(sbx_awards_table_load(w, (const uint8_t *)TABLE, sizeof TABLE - 1, tm + 1, ts, &line, &kind) == 4);
    static const char BAD[] = "E 291 NA 5 8 X\nP K\nZ\n";
    CHECK(sbx_awards_table_load(w, (const uint8_t *)BAD, sizeof BAD - 1, tm + 1, ts, &line, &kind) == -3);
    CHECK(line == 3 && kind == 1);
    CHECK(sbx_awards_lookup(w, "K1ABC", NULL) == -4); /* the failed load left no table */
    CHECK(sbx_awards_table_load(w, (const uint8_t *)TABLE, sizeof TABLE - 1, tm + 1, ts, NULL, NULL) == 4);

    sbx_award_entity e;
    CHECK(sbx_awards_lookup(w, "W1XYZ/6", &e) == 0 && e.dxcc == 291 && e.cq == 3 && e.itu == 6);
    CHECK(sbx_awards_lookup(w, "VE3/N0CALL/P", &e) == 0 && e.dxcc == 1 && strcmp(e.cont, "NA") == 0);
    CHECK(sbx_awards_lookup(w, "N0CALL/MM", &e) == -2);
    CHECK(sbx_awards_lookup(w, "ZZ1ZZ", &e) == -3);
    CHECK(sbx_awards_lookup(w, "W1 X", &e) == -1);
    char name[32];
    CHECK(sbx_awards_lookup(w, "KL7AB", &e) == 0);
    CHECK(sbx_awards_entity_name(w, e.entity, name, sizeof name) == 6 && strcmp(name, "Alaska") == 0);
    CHECK(sbx_awards_entity_name(w, e.entity, name, 6) == -1);

    sbx_award_qso q = q0("K1ABC", 20261201, 120000, NULL, "CW");
    q.freq_hz = 14025000;
    q.state = "MA";
    q.qsl = SBX_QSL_LOTW;
    q.id = 1;
    uint32_t f = sbx_awards_add(w, &q);
    CHECK((f & (SBX_NEW_DXCC | SBX_NEW_STATE | SBX_NEW_ZONE)) == (SBX_NEW_DXCC | SBX_NEW_STATE | SBX_NEW_ZONE));
    q = q0("VE3ABC", 20261201, 121000, "6M", "FT8");
    q.grid = "FN03";
    q.qsl = SBX_QSL_EQSL; /* not accepted by default */
    CHECK((sbx_awards_add(w, &q) & SBX_NEW_GRID) != 0);
    q = q0("K2DEF", 20261201, 122000, "2M", "FM");
    q.prop = "RPT";
    CHECK(sbx_awards_add(w, &q) == SBX_NOT_COUNTED);

    static const char LOG[] =
        "<EOH>\n<CALL:5>G4ABC <QSO_DATE:8>20261202 <TIME_ON:4>1300 <BAND:3>20M <MODE:3>SSB "
        "<QSL_RCVD:1>Y <APP_SHACKBOX_ID:1>3 <EOR>\n"
        "<CALL:5>KL7AB <QSO_DATE:8>20261202 <TIME_ON:4>1400 <BAND:3>20M <MODE:3>SSB "
        "<STATE:2>AK <MY_POTA_REF:6>K-1234 <APP_SHACKBOX_ID:1>4 <EOR>\n";
    CHECK(sbx_awards_add_adif(w, (const uint8_t *)LOG, sizeof LOG - 1) == 2);

    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0) == 4);
    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 1) == 2);
    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_PHONE, 0) == 2);
    int b20 = sbx_awards_band_slot("20m");
    int b6 = sbx_awards_band_slot("6M");
    CHECK(b20 > 3 && b6 > b20 && sbx_awards_band_slot("11M") == -1);
    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, (uint32_t)b20, 0) == 3);
    CHECK(sbx_awards_count(w, SBX_AWARD_WAS, SBX_SLOT_MIXED, 0) == 2);
    CHECK(sbx_awards_count(w, SBX_AWARD_WAS, SBX_SLOT_MIXED, 1) == 1);
    CHECK(sbx_awards_count(w, SBX_AWARD_VUCC, (uint32_t)b6, 0) == 1);
    CHECK(sbx_awards_count(w, SBX_AWARD_VUCC, (uint32_t)b6, 1) == 0);
    CHECK(sbx_awards_goal(SBX_AWARD_VUCC, (uint32_t)b6) == 100);
    CHECK(sbx_awards_goal(SBX_AWARD_WAS, SBX_SLOT_MIXED) == 50);
    CHECK(sbx_awards_progress(w, 0, "K-1234", 20261202) == 1);
    uint32_t counted = 0, skipped = 0;
    CHECK(sbx_awards_totals(w, &counted, &skipped) == 0 && counted == 4 && skipped == 1);

    /* Needed: DXCC by name, WAS by code, WAZ by number. */
    char buf[4096];
    CHECK(sbx_awards_needed(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0, 0, buf, sizeof buf) == -1);
    CHECK(sbx_awards_needed(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 1, 0, buf, sizeof buf) == 6
          && strcmp(buf, "Alaska") == 0);
    CHECK(sbx_awards_needed(w, SBX_AWARD_WAS, SBX_SLOT_MIXED, 0, 0, buf, sizeof buf) == 2
          && strcmp(buf, "AL") == 0);
    CHECK(sbx_awards_needed(w, SBX_AWARD_WAS, SBX_SLOT_MIXED, 0, 47, buf, sizeof buf) == 2);
    CHECK(sbx_awards_needed(w, SBX_AWARD_WAS, SBX_SLOT_MIXED, 0, 48, buf, sizeof buf) == -1);
    CHECK(sbx_awards_needed(w, SBX_AWARD_WAZ, SBX_SLOT_MIXED, 0, 0, buf, sizeof buf) == 1
          && strcmp(buf, "2") == 0);

    sbx_award_cand c;
    memset(&c, 0, sizeof c);
    c.call = "W6XYZ";
    c.band_slot = b6;
    c.mode_group = 3;
    c.grid = "DM04";
    c.park = "K-0001";
    CHECK(sbx_awards_new_one(w, &c) == (SBX_NEW_DXCC_BAND | SBX_NEW_DXCC_MODE | SBX_NEW_ZONE | SBX_NEW_GRID | SBX_NEW_PARK));
    CHECK(sbx_awards_set_accept(w, SBX_AWARD_DXCC, SBX_QSL_CARD | SBX_QSL_LOTW | SBX_QSL_EQSL) == 0);
    CHECK(sbx_awards_set_accept(w, 42, 1) == -1);
    sbx_awards_clear(w);
    CHECK(sbx_awards_add_adif(w, (const uint8_t *)LOG, sizeof LOG - 1) == 2);
    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0) == 2);

    /* ---- export since a marker, resumed */
    char exp[700];
    sbx_logsync_exported ex;
    CHECK(sbx_logsync_export_adif((const uint8_t *)LOG, sizeof LOG - 1, 0, (uint8_t *)exp, 200, &ex) == 0);
    CHECK(ex.records == 1 && ex.through == 3 && ex.remaining == 1);
    CHECK(sbx_logsync_export_adif((const uint8_t *)LOG, sizeof LOG - 1, ex.through, (uint8_t *)exp, 200, &ex) == 0);
    CHECK(ex.records == 1 && ex.through == 4 && ex.remaining == 0);
    CHECK(sbx_logsync_export_adif((const uint8_t *)LOG, sizeof LOG - 1, 0, (uint8_t *)exp, 20, &ex) == -2);

    /* ---- LoTW report through the callback */
    static const char REPORT[] =
        "LoTW report\n<APP_LoTW_LASTQSL:19>2026-12-17 21:14:03\n<eoh>\n"
        "<CALL:5>VE3AB<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261201<TIME_ON:6>102000<QSL_RCVD:1>Y"
        "<DXCC:1>1<CQZ:1>4<STATE:2>ON<eor>\n"
        "<CALL:5>K2DEF<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261202<TIME_ON:6>120000<QSL_RCVD:1>N<eor>\n";
    int n = 0;
    char last[32];
    CHECK(sbx_logsync_lotw_read((const uint8_t *)REPORT, sizeof REPORT - 1, on_qsl, &n, last, sizeof last) == 1);
    CHECK(n == 1 && qsls_seen == 1 && strcmp(last, "2026-12-17 21:14:03") == 0);
    CHECK(sbx_logsync_lotw_read((const uint8_t *)"<html>", 6, on_qsl, &n, NULL, 0) == -1);
    CHECK(sbx_logsync_lotw_query("n0call", "pw&x", "", buf, sizeof buf) > 0
          && strstr(buf, "password=pw%26x") != NULL);

    /* ---- satellite confirmations match only the same bird */
    sbx_lotw_qsl sq;
    memset(&sq, 0, sizeof sq);
    strcpy(sq.call, "K7SAT");
    strcpy(sq.band, "2M");
    strcpy(sq.mode, "FM");
    strcpy(sq.prop, "SAT");
    strcpy(sq.sat, "SO-50");
    sq.date = 20261202;
    sq.time = 150000;
    /* same satellite: a match */
    CHECK(sbx_logsync_lotw_match(&sq, "K7SAT", "2M", "FM", "SO-50", 20261202, 150500) == 1);
    /* a different satellite: no match */
    CHECK(sbx_logsync_lotw_match(&sq, "K7SAT", "2M", "FM", "AO-91", 20261202, 150500) == 0);
    /* a terrestrial contact never takes a satellite confirmation */
    CHECK(sbx_logsync_lotw_match(&sq, "K7SAT", "2M", "FM", NULL, 20261202, 150500) == 0);

    /* ---- upload bodies; the redacted copy never holds the secret */
    const char *secret = "s3cret!";
    q = q0("K1ABC", 20261201, 123400, "20M", "SSB");
    char red[4096];
    int len = sbx_logsync_clublog("op@example.com", secret, "N0CALL", "APIKEY", &q, buf, sizeof buf);
    CHECK(len > 0 && strncmp(buf, "email=op%40example.com&password=s3cret%21&", 42) == 0);
    CHECK(sbx_logsync_redact(buf, red, sizeof red) > 0 && strstr(red, "s3cret") == NULL && strstr(red, "APIKEY") == NULL);
    CHECK(sbx_logsync_clublog("e", "p", "c", "k", &q, buf, 30) == -1);
    CHECK(sbx_logsync_clublog_reply(403, (const uint8_t *)"", 0) == 4);
    len = sbx_logsync_qrz(secret, "N0CALL", &q, 0, buf, sizeof buf);
    CHECK(len > 0 && strncmp(buf, "KEY=s3cret%21&ACTION=INSERT&ADIF=", 33) == 0);
    CHECK(sbx_logsync_redact(buf, red, sizeof red) > 0 && strstr(red, "s3cret") == NULL);
    uint64_t logid = 0;
    static const char QR[] = "RESULT=OK&LOGID=77&COUNT=1";
    CHECK(sbx_logsync_qrz_reply((const uint8_t *)QR, sizeof QR - 1, &logid) == 0 && logid == 77);
    len = sbx_logsync_eqsl("N0CALL", secret, &q, buf, sizeof buf);
    CHECK(len > 0 && sbx_logsync_redact(buf, red, sizeof red) > 0 && strstr(red, "s3cret") == NULL);
    CHECK(strncmp(sbx_logsync_user_agent(), "ShackBox/", 9) == 0);

    /* ---- pairing, a session, one frame each way */
    /* Eight bytes each, no NUL (GCC 15 refuses a string literal here). */
    uint8_t rid[8] = {'R', 'A', 'D', 'I', 'O', '0', '0', '1'};
    uint8_t pid[8] = {'S', 'H', 'A', 'C', 'K', 'P', 'C', '1'};
    uint8_t rn[16], pn[16];
    memset(rn, 1, 16);
    memset(pn, 2, 16);
    uint8_t proof[16], proof2[16], kr[32], kp[32], sr[32], sp[32];
    CHECK(sbx_logsync_pair_proof("482916", rn, pn, proof) == 0);
    CHECK(sbx_logsync_pair_proof("482916", rn, pn, proof2) == 0 && sbx_logsync_same16(proof, proof2));
    CHECK(sbx_logsync_pair_proof("482917", rn, pn, proof2) == 0 && !sbx_logsync_same16(proof, proof2));
    CHECK(sbx_logsync_pair_key("482916", rid, pid, rn, pn, kr) == 0);
    CHECK(sbx_logsync_pair_key("482916", rid, pid, rn, pn, kp) == 0 && memcmp(kr, kp, 32) == 0);
    CHECK(sbx_logsync_fingerprint(kr) == sbx_logsync_fingerprint(kp) && sbx_logsync_fingerprint(NULL) == 0);
    CHECK(sbx_logsync_auth_proof(kp, rn, pn, proof) == 0);
    CHECK(sbx_logsync_paired_proof(kr, pn, proof2) == 0);
    CHECK(sbx_logsync_session_key(kr, rn, pn, sr) == 0 && sbx_logsync_session_key(kp, rn, pn, sp) == 0);
    CHECK(memcmp(sr, sp, 32) == 0);
    CHECK(sbx_logsync_pair_key(NULL, rid, pid, rn, pn, kr) == -1);

    sbx_logsync_rx radio_rx, pc_rx;
    memset(&radio_rx, 0, sizeof radio_rx);
    memset(&pc_rx, 0, sizeof pc_rx);
    sbx_logsync_rx_open(&radio_rx, sr);
    sbx_logsync_rx_open(&pc_rx, sp);
    uint8_t frame[200], ack[4] = {0, 0, 0, 4};
    int fl = sbx_logsync_frame_encode(9, 1, ack, 4, sp, frame, sizeof frame);
    CHECK(fl == SBX_LOGSYNC_HEAD + 4 + SBX_LOGSYNC_TAG);
    uint32_t k = 0, s = 0, off = 0, pl = 0;
    CHECK(sbx_logsync_rx_take(&radio_rx, frame, (uint32_t)fl - 1, &k, &s, &off, &pl) == 0);
    CHECK(sbx_logsync_rx_take(&radio_rx, frame, (uint32_t)fl, &k, &s, &off, &pl) == fl);
    CHECK(k == 9 && s == 1 && pl == 4 && frame[off + 3] == 4);
    CHECK(sbx_logsync_rx_take(&radio_rx, frame, (uint32_t)fl, &k, &s, &off, &pl) == -4); /* replay */
    fl = sbx_logsync_frame_encode(11, 1, NULL, 0, sr, frame, sizeof frame);
    CHECK(sbx_logsync_rx_take(&pc_rx, frame, (uint32_t)fl, &k, &s, &off, &pl) == fl && k == 11);
    frame[2] ^= 1;
    CHECK(sbx_logsync_rx_take(&pc_rx, frame, (uint32_t)fl, &k, &s, &off, &pl) == -1);
    CHECK(sbx_logsync_frame_encode(99, 1, NULL, 0, sr, frame, sizeof frame) == -1);
    CHECK(sbx_logsync_frame_encode(11, 1, NULL, 0, sr, frame, 10) == -5);

    /* ---- shipped DXCC list, cty.csv table, confirmations, TQSL export */
    {
        unsigned char *w2m = malloc(ws + 3);
        void *w2 = w2m + 1;
        CHECK(sbx_awards_work_init(w2, ws) == 0);
        CHECK(sbx_awards_dxcc_status(291) == 1 && sbx_awards_dxcc_status(2) == 2);
        CHECK(sbx_awards_dxcc_status(0) == 0 && sbx_awards_dxcc_status(900) == 0 && sbx_awards_dxcc_status(70000) == 0);
        char nm[40];
        CHECK(sbx_awards_dxcc_name(1, nm, sizeof nm) == 6 && strcmp(nm, "CANADA") == 0);
        CHECK(sbx_awards_dxcc_name(1, nm, 6) == -1 && sbx_awards_dxcc_name(900, nm, sizeof nm) == -1);

        uint32_t c1 = sbx_awards_cty_size((const uint8_t *)CTY, sizeof CTY - 1, 1);
        uint32_t c0 = sbx_awards_cty_size((const uint8_t *)CTY, sizeof CTY - 1, 0);
        CHECK(c1 > c0 && c0 > 0);
        unsigned char *cm = malloc(c1 + 3);
        CHECK(sbx_awards_cty_load(w2, (const uint8_t *)CTY, sizeof CTY - 1, 1, cm + 1, c1 - 1, NULL, NULL) == -2);
        CHECK(sbx_awards_cty_load(w2, (const uint8_t *)CTY, sizeof CTY - 1, 1, cm + 1, c1, NULL, NULL) == 3);
        CHECK(sbx_awards_lookup(w2, "N0CALL", &e) == 0 && e.dxcc == 291 && e.cq == 4);
        CHECK(sbx_awards_lookup(w2, "W6ABC", &e) == 0 && e.cq == 3 && e.itu == 6);
        CHECK(sbx_awards_lookup(w2, "IG9ABC", &e) == 0 && e.dxcc == 248 && strcmp(e.cont, "AF") == 0);
        static const char BADCTY[] = "K,USA,291,NA,5,8,0,0,0,K;\nVE,Canada,1,XX,5,9,0,0,0,VE;\n";
        CHECK(sbx_awards_cty_load(w2, (const uint8_t *)BADCTY, sizeof BADCTY - 1, 1, cm + 1, c1, &line, &kind) == -3);
        CHECK(line == 2 && kind == 2);
        CHECK(sbx_awards_cty_load(w2, (const uint8_t *)CTY, sizeof CTY - 1, 0, cm + 1, c0, NULL, NULL) == 3);
        CHECK(sbx_awards_lookup(w2, "N0CALL", &e) == 0 && e.cq == 5); /* whole calls left out */

        sbx_award_qso a = q0("W1BAW", 20261201, 120000, "20M", "CW");
        a.qsl = SBX_QSL_LOTW;
        sbx_awards_add(w2, &a);
        a = q0("VE3AB", 20261201, 120500, "20M", "SSB");
        sbx_awards_add(w2, &a);
        a = q0("VQ9AB", 19900101, 120000, "20M", "CW");
        a.dxcc = 8; /* deleted (Aldabra) */
        sbx_awards_add(w2, &a);
        CHECK(sbx_awards_count(w2, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0) == 3);
        CHECK(sbx_awards_dxcc_count(w2, SBX_SLOT_MIXED, 0, 0) == 2);
        CHECK(sbx_awards_dxcc_count(w2, SBX_SLOT_MIXED, 0, 1) == 1);
        CHECK(sbx_awards_dxcc_count(w2, SBX_SLOT_MIXED, 1, 0) == 1);
        CHECK(sbx_awards_dxcc_count(w2, 999, 0, 0) == 0);
        CHECK(sbx_awards_dxcc_needed(w2, SBX_SLOT_MIXED, 0, 0) == 3);   /* Afghanistan, first current code */
        CHECK(sbx_awards_dxcc_needed(w2, SBX_SLOT_MIXED, 0, 337) != 0);
        CHECK(sbx_awards_dxcc_needed(w2, SBX_SLOT_MIXED, 0, 338) == 0); /* 340 - 2 worked */
        CHECK(sbx_awards_dxcc_needed(w2, SBX_SLOT_MIXED, 1, 338) != 0); /* 340 - 1 confirmed */
        CHECK(sbx_awards_dxcc_needed(w2, SBX_SLOT_MIXED, 1, 339) == 0);
        int s20 = sbx_awards_band_slot("20M");
        CHECK((sbx_awards_new_dxcc(w2, 1, s20, 2) & (SBX_NEW_DXCC | SBX_NEW_DXCC_BAND | SBX_NEW_DXCC_MODE)) == 0);
        CHECK((sbx_awards_new_dxcc(w2, 1, sbx_awards_band_slot("40M"), 1)) == (SBX_NEW_DXCC_BAND | SBX_NEW_DXCC_MODE));
        CHECK(sbx_awards_new_dxcc(w2, 223, -1, 0) == SBX_NEW_DXCC);

        static const char DL[] =
            "<ADIF_VER:5>3.1.4<EOH>\n"
            "<CALL:5>VE3AB<QSO_DATE:8>20261201<TIME_ON:4>1210<BAND:3>20M<MODE:3>SSB<LOTW_QSL_RCVD:1>Y<EOR>\n"
            "<CALL:5>W1BAW<QSO_DATE:8>20261201<TIME_ON:4>1200<BAND:3>20M<MODE:2>CW<QSL_RCVD:1>V<EOR>\n"
            "<CALL:5>ZS1AB<QSO_DATE:8>20261201<TIME_ON:4>1200<BAND:3>20M<MODE:2>CW<EQSL_QSL_RCVD:1>Y<EOR>\n";
        CHECK(sbx_logsync_confirm_read((const uint8_t *)DL, sizeof DL - 1, SBX_QSL_CARD | SBX_QSL_LOTW, on_confirm, NULL) == 2);
        CHECK(confirms == 2 && confirm_lotw == 1);
        CHECK(sbx_logsync_confirm_read((const uint8_t *)DL, sizeof DL - 1, 0, on_confirm, NULL) == 0);

        static const char LOGF[] =
            "<CALL:5>W2ABC<QSO_DATE:8>20261202<TIME_ON:4>0900<BAND:3>40M<MODE:2>CW<RST_SENT:3>599<APP_SHACKBOX_ID:1>1<EOR>\n"
            "<CALL:5>K2DEF<QSO_DATE:8>20261202<TIME_ON:4>1500<BAND:2>2M<MODE:2>FM<PROP_MODE:3>SAT<APP_SHACKBOX_ID:1>2<EOR>\n"
            "<CALL:5>G4ABC<QSO_DATE:8>20261202<TIME_ON:4>1100<BAND:3>20M<MODE:3>FT4<APP_SHACKBOX_ID:1>3<EOR>\n";
        char tq[600];
        sbx_logsync_tqsl r;
        CHECK(sbx_logsync_export_tqsl((const uint8_t *)LOGF, sizeof LOGF - 1, 0, "W1BAW", 1, (uint8_t *)tq, sizeof tq - 1, &r) == 0);
        tq[r.bytes] = 0;
        CHECK(r.records == 2 && r.skipped == 1 && r.first_skipped == 2 && r.through == 3 && r.remaining == 0);
        CHECK(strstr(tq, "<EOH>") && strstr(tq, "<MODE:4>MFSK") && strstr(tq, "<SUBMODE:3>FT4"));
        CHECK(strstr(tq, "<STATION_CALLSIGN:5>W1BAW") && !strstr(tq, "RST_SENT") && !strstr(tq, "K2DEF"));
        CHECK(sbx_logsync_export_tqsl((const uint8_t *)LOGF, sizeof LOGF - 1, 1, NULL, 0, (uint8_t *)tq, 30, &r) == -2);

        sbx_awards_work_done(w2);
        free(cm);
        free(w2m);
    }

    sbx_awards_work_done(w);
    CHECK(sbx_awards_count(w, SBX_AWARD_DXCC, SBX_SLOT_MIXED, 0) == 0);
    CHECK(sbx_awards_lookup(w, "K1ABC", &e) == SBX_AWARDS_BAD_WORK);
    free(tm);
    free(wm);
    printf(fail ? "test_awards: %d FAILED\n" : "test_awards: all passed\n", fail);
    return fail != 0;
}
