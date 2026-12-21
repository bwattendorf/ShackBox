/* Host test of the CHIRP import's C interface (shackbox_chirp.h): work
 * areas, the whole-file convert into MEMORY.CSV and MEMEXT.CSV, the
 * streaming reader fed a byte at a time, receive-only marking, a caller's
 * coverage, the stock plan, lines both ways, refusals. Made-up channels. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_chirp.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char CSV[] =
    "\xEF\xBB\xBF"
    "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\r\n"
    "3,Rpt Minus,146.940000,-,0.600000,TSQL,88.5,123.0,023,NN,023,Tone->Tone,NFM,5.00,S,,,,,,\r\n"
    "1,Simplex,146.520000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "2,\"DCS, cross\",442.100000,+,5.000000,Cross,88.5,88.5,031,RN,612,DTCS->DTCS,FM,12.50,P,,Club,,,,\r\n"
    "4,NOAA,162.550000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "5,Odd split,146.520000,split,152.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "6,Bad tone,146.940000,-,0.600000,Tone,150.0,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "1,Again,146.550000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "7,Gap,300.000000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,\r\n"
    "8,Off,146.520000,off,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,,,,,,";

static const char MEM_WANT[] =
    "# ShackBox memory channels, imported from CHIRP: CH,FREQUENCY (MHz),MODE,NAME\r\n"
    "CH,FREQUENCY,MODE,NAME\r\n"
    "1,146.520000,FM,Simplex\r\n"
    "2,442.100000,FM,DCS  cross\r\n"
    "3,146.940000,FM,Rpt Minus\r\n"
    "4,162.550000,FM,NOAA\r\n"
    "5,146.520000,FM,Odd split\r\n"
    "8,146.520000,FM,Off\r\n";

static const char EXT_WANT[] =
    "# ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV\r\n"
    "CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n"
    "2,442.100000,+,5.000000,D031R,D612N,P,,,Club\r\n"
    "3,146.940000,-,0.600000,T123.0,T123.0,S,N,,\r\n"
    "4,162.550000,,,,,,,RXONLY:rx-band,\r\n"
    "5,146.520000,split,152.000000,,,,,RXONLY:tx-band,\r\n"
    "8,146.520000,off,,,,,,RXONLY:off,\r\n";

static int calls;
static int vhf_only(uint32_t hz)
{
    calls++;
    return hz >= 100000000u && hz <= 200000000u;
}

int main(void)
{
    uint32_t size = sbx_chirp_work_size();
    unsigned char *mem = malloc(size + 3);
    void *w = mem + 3;                  /* any alignment */
    sbx_chirp_chan chans[100];
    sbx_chirp_report reps[16];
    sbx_chirp_summary sum;
    char m[SBX_CHIRP_MEM_TEXT_MAX], e[SBX_CHIRP_EXT_TEXT_MAX];
    sbx_chirp_opts plan0 = { SBX_CHIRP_REGION_US, 0, 0 }, bad = { 7, -1, 0 }, badplan = { 0, 5, 0 };
    int n;

    CHECK(sizeof(sbx_chirp_chan) == SBX_CHIRP_CHAN_SIZE);
    CHECK(sizeof(sbx_chirp_report) == SBX_CHIRP_REPORT_SIZE);
    CHECK(size > 1000 && size < 2000);
    CHECK(sbx_chirp_init_in(0, size, 0) == -1);
    CHECK(sbx_chirp_init_in(w, size - 1, 0) == -2);
    CHECK(sbx_chirp_init_in(w, size, &bad) == SBX_CHIRP_BAD_OPTS);
    CHECK(sbx_chirp_init_in(w, size, &badplan) == SBX_CHIRP_BAD_OPTS);
    CHECK(sbx_chirp_header_in(w) == SBX_CHIRP_BAD_WORK);
    CHECK(sbx_chirp_init_in(w, size, 0) == 0);

    /* the whole file */
    n = sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 100, reps, 16,
                             m, sizeof m, e, sizeof e, &sum);
    CHECK(n == 9);
    CHECK(sum.rows == 9 && sum.imported == 3 && sum.rx_only == 3 && sum.skipped == 3 && sum.reports_lost == 0);
    CHECK(sum.mem_len == strlen(MEM_WANT) && memcmp(m, MEM_WANT, sum.mem_len) == 0);
    CHECK(sum.ext_len == strlen(EXT_WANT) && memcmp(e, EXT_WANT, sum.ext_len) == 0);
    if (sum.ext_len != strlen(EXT_WANT))
        printf("%.*s", (int)sum.ext_len, e);
    /* reports in file order, lines from 1 (the header) */
    CHECK(reps[0].line == 2 && reps[0].ch == 3 && reps[0].outcome == SBX_CHIRP_IMPORTED);
    CHECK(reps[3].line == 5 && reps[3].outcome == SBX_CHIRP_RX_ONLY && reps[3].why == SBX_CHIRP_WHY_RX_OUTSIDE_BAND);
    CHECK(reps[4].why == SBX_CHIRP_WHY_TX_OUTSIDE_BAND);
    CHECK(reps[5].line == 7 && reps[5].ch == 6 && reps[5].outcome == SBX_CHIRP_SKIPPED && reps[5].why == SBX_CHIRP_WHY_TONE);
    CHECK(reps[6].why == SBX_CHIRP_WHY_LOCATION_REPEAT && reps[6].ch == 1);
    CHECK(reps[7].why == SBX_CHIRP_WHY_NOT_COVERED);
    CHECK(reps[8].line == 10 && reps[8].why == SBX_CHIRP_WHY_DUPLEX_OFF);
    /* channels sorted, with their extras */
    CHECK(chans[0].ch == 1 && chans[1].ch == 2 && chans[2].ch == 3);
    CHECK(chans[1].tx_hz == 447100000u && chans[1].duplex == SBX_CHIRP_DUPLEX_PLUS);
    CHECK(chans[1].tx_sq == SBX_CHIRP_SQ_DCS && chans[1].tx_dcs == 031 && chans[1].tx_dcs_inv == 1);
    CHECK(chans[1].rx_sq == SBX_CHIRP_SQ_DCS && chans[1].rx_dcs == 0612 && chans[1].rx_dcs_inv == 0);
    CHECK(chans[1].skip == SBX_CHIRP_SKIP_PRIORITY && strcmp(chans[1].comment, "Club") == 0);
    CHECK(strcmp(chans[1].name, "DCS  cross") == 0 && (chans[1].drops & SBX_CHIRP_DROP_NAME));
    CHECK(chans[2].tx_tone_dhz == 1230 && chans[2].rx_tone_dhz == 1230 && chans[2].narrow == 1 && chans[2].mode == 6);
    CHECK(chans[5].ch == 8 && chans[5].tx_hz == 0 && chans[5].rx_only == SBX_CHIRP_WHY_DUPLEX_OFF);
    CHECK(strcmp(sbx_chirp_why_text(SBX_CHIRP_WHY_TX_OUTSIDE_BAND), "TX outside amateur bands") == 0);
    CHECK(strcmp(sbx_chirp_why_text(99), "?") == 0);

    /* too small buffers, too few channels and reports */
    CHECK(sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 100, reps, 16,
                               m, 100, e, sizeof e, &sum) == SBX_CHIRP_E_MEM_SMALL);
    CHECK(sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 2, reps, 4,
                               m, sizeof m, e, sizeof e, &sum) == 4);
    CHECK(sum.reports_lost == 5 && sum.imported + sum.rx_only == 2);
    CHECK(reps[2].why == SBX_CHIRP_WHY_FULL && reps[2].line == 4);
    CHECK(sbx_chirp_convert_in(w, (const uint8_t *)"CH,FREQUENCY\n", 13, chans, 100, reps, 16,
                               m, sizeof m, e, sizeof e, &sum) == SBX_CHIRP_E_NOTCHIRP);
    CHECK(sbx_chirp_convert_in(w, 0, 0, chans, 100, reps, 16, m, sizeof m, e, sizeof e, &sum) == SBX_CHIRP_E_EMPTY);
    CHECK(sbx_chirp_convert_in(w, 0, 5, chans, 100, reps, 16, m, sizeof m, e, sizeof e, &sum) == SBX_CHIRP_E_ARGS);

    /* back to the full result, then streaming a byte at a time gives the
     * same reports */
    CHECK(sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 100, reps, 16,
                               m, sizeof m, e, sizeof e, &sum) == 9);
    {
        sbx_chirp_report r;
        sbx_chirp_chan c;
        int k = 0;
        uint32_t used;

        CHECK(sbx_chirp_reset_in(w) == 0);
        for (size_t i = 0; i < strlen(CSV); i++) {
            used = 0;
            if (sbx_chirp_feed_in(w, (const uint8_t *)CSV + i, 1, &used, &r, &c) == 1) {
                CHECK(k < 9 && r.line == reps[k].line && r.why == reps[k].why);
                k++;
            }
            CHECK(used == 1);
        }
        CHECK(k == 8);                  /* the last row has no line end */
        while (sbx_chirp_end_in(w, &r, &c) == 1) {
            CHECK(r.line == 10 && c.ch == 8);
            k++;
        }
        CHECK(k == 9 && sbx_chirp_header_in(w) == SBX_CHIRP_H_OK);
    }

    /* lines both ways */
    {
        char line[SBX_CHIRP_EXT_LINE_MAX + 1];
        sbx_chirp_chan back;

        CHECK(sbx_chirp_memory_line(&chans[0], line, sizeof line) == 25 && strcmp(line, "1,146.520000,FM,Simplex\r\n") == 0);
        CHECK(sbx_chirp_memory_line(&chans[0], line, 10) == -1);
        n = sbx_chirp_ext_line(&chans[1], line, sizeof line);
        CHECK(n > 0 && strcmp(line, "2,442.100000,+,5.000000,D031R,D612N,P,,,Club\r\n") == 0);
        CHECK(sbx_chirp_ext_parse(line, (uint32_t)n - 2, &back) == 1);
        CHECK(back.ch == 2 && back.tx_hz == chans[1].tx_hz && back.tx_dcs == 031 && back.rx_dcs == 0612 && back.skip == 2);
        CHECK(sbx_chirp_ext_parse("# x", 3, &back) == 0);
        CHECK(sbx_chirp_ext_parse("2,442.1,+,,,,,,,", 16, &back) == -1);
        back = chans[1];
        back.tx_tone_dhz = 1500;
        back.tx_sq = SBX_CHIRP_SQ_TONE;         /* 150.0 Hz is not one of the 50 */
        CHECK(sbx_chirp_ext_line(&back, line, sizeof line) == -1);
    }

    /* a caller's coverage, and stock plan 0 (Europe: 2 m is 144..146) */
    {
        sbx_chirp_opts cov = { SBX_CHIRP_REGION_US, -1, vhf_only };

        CHECK(sbx_chirp_init_in(w, size, &cov) == 0);
        n = sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 100, reps, 16,
                                 m, sizeof m, e, sizeof e, &sum);
        CHECK(n == 9 && calls > 0);
        CHECK(reps[2].why == SBX_CHIRP_WHY_NOT_COVERED);    /* 442.1 */
        CHECK(sbx_chirp_init_in(w, size, &plan0) == 0);
        n = sbx_chirp_convert_in(w, (const uint8_t *)CSV, (uint32_t)strlen(CSV), chans, 100, reps, 16,
                                 m, sizeof m, e, sizeof e, &sum);
        CHECK(reps[0].why == SBX_CHIRP_WHY_RX_OUTSIDE_BAND);   /* 146.94 */
        CHECK(reps[1].why == SBX_CHIRP_WHY_RX_OUTSIDE_BAND);   /* 146.52 */
        CHECK(reps[2].why == SBX_CHIRP_WHY_RX_OUTSIDE_BAND);   /* 442.1 */
        CHECK(sum.imported == 0);
    }

    sbx_chirp_work_done(w);
    CHECK(sbx_chirp_feed_in(w, (const uint8_t *)"x", 1, 0, 0, 0) == SBX_CHIRP_BAD_WORK);
    CHECK(sbx_chirp_convert_in(w, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0) == SBX_CHIRP_BAD_WORK);
    free(mem);
    printf("test_chirp: %s (%d failed)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
