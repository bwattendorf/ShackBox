/* Host check of the DX cluster C interface the way the ShackBox firmware
 * would call it: lend the memory, feed a made-up telnet stream in pieces,
 * read the store (newest first, with continent/entity/needed), the solar
 * and announcement lines, apply a filter, and resolve a call. Every
 * callsign here is made up (W1BAW is Bruce's own).
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_dxc.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL dxc line %d: %s\n", __LINE__, #c); return 1; } } while (0)

/* A chunk of a cluster stream: spots, a WWV line, an announcement, a login
 * prompt and chatter, with CRLF line ends, split mid-line to prove the
 * assembler holds a partial line across feeds. */
static const char stream_a[] =
    "login: \r\n"
    "Hello and welcome to the test cluster\r\n"
    "DX de K1ABC:     14074.0  DL1XYZ        FT8 -12 dB          2359Z\r\n"
    "DX de K2DEF:      7030.0  JA1ABC        CW  599            2358Z\r\n"
    "WWV de AE5E <18>:   SFI=90, A=4, K=1, No Storms\r\n"
    "To ALL de W1BAW: Net on 3.925 at 0100Z\r\n"
    "DX de K1ABC:     14074.0  DL1X";   /* unfinished line */
static const char stream_b[] =
    "YZ        FT8 again          0005Z\r\n"; /* completes the DL1XYZ spot */

int main(void)
{
    uint32_t need = sbx_dxc_work_size();
    CHECK(need > 1000 && need < 200000);
    uint8_t *mem = malloc(need + 3);
    CHECK(mem != NULL);
    void *w = mem + 3; /* any alignment */

    CHECK(sbx_dxc_work_init(NULL, need) == -1);
    CHECK(sbx_dxc_work_init(w, need - 1) == -2);
    CHECK(sbx_dxc_count(w) == -1); /* never made */
    CHECK(sbx_dxc_work_init(w, need) == 0);

    /* Exact-frequency, generous window so the repeat DL1XYZ is a dup. */
    sbx_dxc_config(w, 3600, 0, 0);

    int64_t now = 1000;
    int added = sbx_dxc_feed(w, (const uint8_t *)stream_a, (int)strlen(stream_a), now);
    /* Two complete spots (DL1XYZ, JA1ABC); the WWV, announce, prompt and
     * chatter store no spot; the unfinished DL1XYZ line waits. */
    CHECK(added == 2);
    CHECK(sbx_dxc_count(w) == 2);
    /* The last complete line of stream_a was the announcement. */
    CHECK(sbx_dxc_last_kind(w) == SBX_DXC_KIND_ANNOUNCE);
    struct sbx_dxc_announce an;
    CHECK(sbx_dxc_last_announce(w, &an) == 1);
    CHECK(strcmp((char *)an.from, "W1BAW") == 0);
    CHECK(strcmp((char *)an.text, "Net on 3.925 at 0100Z") == 0);

    /* Finish the held line: same spotter+call+freq within the window -> a
     * dedup refresh, not a new spot. */
    now = 1100;
    added = sbx_dxc_feed(w, (const uint8_t *)stream_b, (int)strlen(stream_b), now);
    CHECK(added == 0);
    CHECK(sbx_dxc_count(w) == 2);

    /* Newest first: the refreshed DL1XYZ (last seen 1100) is newest. */
    struct sbx_dxc_spot sp;
    CHECK(sbx_dxc_get(w, 0, &sp) == 1);
    CHECK(strcmp((char *)sp.dx, "DL1XYZ") == 0);
    CHECK(strcmp((char *)sp.spotter, "K1ABC") == 0);
    CHECK(sp.freq_hz == 14074000);
    CHECK(sp.mode == SBX_DXC_MODE_FT8);
    CHECK(sp.band == sbx_dxc_band_of(14074000));
    CHECK(sp.count == 2);         /* reported twice */
    CHECK(sp.last == 1100);
    CHECK(sp.dxcc == 230);        /* Germany */
    CHECK(strcmp((char *)sp.continent, "EU") == 0);
    CHECK(sp.needed == SBX_DXC_NEEDED_NEWENTITY); /* nothing worked yet */

    CHECK(sbx_dxc_get(w, 1, &sp) == 1);
    CHECK(strcmp((char *)sp.dx, "JA1ABC") == 0);
    CHECK(sp.dxcc == 339);        /* Japan */
    CHECK(strcmp((char *)sp.continent, "AS") == 0);
    CHECK(sbx_dxc_get(w, 2, &sp) == 0); /* past the end */

    /* Mark Japan worked on any band/mode: that spot becomes Worked. */
    CHECK(sbx_dxc_worked_add(w, 339, 0xFF, SBX_DXC_MODE_UNKNOWN) == 1);
    CHECK(sbx_dxc_get(w, 1, &sp) == 1);
    CHECK(strcmp((char *)sp.dx, "JA1ABC") == 0);
    CHECK(sp.needed == SBX_DXC_NEEDED_WORKED);

    /* Filter: only EU. The JA spot drops out. */
    sbx_dxc_set_filter(w, 0, 0, 1u << SBX_DXC_CONT_EU);
    CHECK(sbx_dxc_count_filtered(w) == 1);
    CHECK(sbx_dxc_get_filtered(w, 0, &sp) == 1);
    CHECK(strcmp((char *)sp.dx, "DL1XYZ") == 0);
    CHECK(sbx_dxc_get_filtered(w, 1, &sp) == 0);

    /* Filter by band + mode: 20 m FT8 keeps DL1XYZ, drops the 40 m CW. */
    sbx_dxc_set_filter(w, sbx_dxc_band_bit((uint8_t)sbx_dxc_band_of(14074000)),
                       1u << SBX_DXC_MODE_FT8, 0);
    CHECK(sbx_dxc_count_filtered(w) == 1);

    /* Solar line read back. */
    CHECK(sbx_dxc_feed_line(w, (const uint8_t *)"WWV de VE7CC <21>: SFI=73, A=5, K=2",
                            (int)strlen("WWV de VE7CC <21>: SFI=73, A=5, K=2"), 1200)
          == SBX_DXC_KIND_WWV);
    struct sbx_dxc_solar sol;
    CHECK(sbx_dxc_last_solar(w, &sol) == 1);
    CHECK(sol.sfi == 73 && sol.a == 5 && sol.k == 2 && sol.r == -1 && sol.utc_hour == 21);

    /* Stateless resolve. */
    uint16_t dxcc = 0xFFFF;
    uint8_t cont[3] = {9, 9, 9};
    CHECK(sbx_dxc_resolve((const uint8_t *)"W1BAW", 5, &dxcc, cont) == 1);
    CHECK(dxcc == 291 && strcmp((char *)cont, "NA") == 0);
    CHECK(sbx_dxc_resolve((const uint8_t *)"QZ9ZZZ", 6, &dxcc, cont) == 0);
    CHECK(dxcc == 0 && cont[0] == 0);

    /* A garbage line never crashes and stores nothing. */
    CHECK(sbx_dxc_feed_line(w, (const uint8_t *)"\x01\x02 not a line", 14, 1300)
          == SBX_DXC_KIND_IGNORE);

    /* Clear and done. */
    sbx_dxc_clear(w);
    CHECK(sbx_dxc_count(w) == 0);
    sbx_dxc_work_done(w);
    CHECK(sbx_dxc_count(w) == -1); /* refused after done */

    free(mem);
    printf("PASS dxc\n");
    return 0;
}
