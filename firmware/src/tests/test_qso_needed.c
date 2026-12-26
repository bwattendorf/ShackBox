/* The entry card's "needed" line: what app/qso_needed.c asks the engine for
 * a record about to be saved (the engine itself: tests/test_needed.c). */
#include <stdio.h>
#include <string.h>
#include "qso_needed.h"
#include "needed.h"
#include "lang.h"

static int checks, failed, asked, a_path, a_lang;
static char a_call[16], a_band[8], a_mode[16];
static struct needed_extra a_x;
static const char *word = "PATH";

#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("%d: %s\n", __LINE__, #c); } } while (0)

const char *lang_str(unsigned id) { (void)id; return word; }

int needed_line(const char *call, const char *band, const char *mode, const char *submode, int path,
                const struct needed_extra *x, int lang, char *out, uint32_t cap)
{
    (void)submode;
    asked++;
    a_path = path;
    a_lang = lang;
    a_x = *x;
    snprintf(a_call, sizeof a_call, "%s", call);
    snprintf(a_band, sizeof a_band, "%s", band);
    snprintf(a_mode, sizeof a_mode, "%s", mode);
    return snprintf(out, cap, "new entity");
}

int main(void)
{
    struct sbx_logj_entry e;
    char out[96];

    memset(&e, 0, sizeof e);
    out[0] = 'x';
    CHECK(qso_needed_line(&e, out, sizeof out) == 0 && !out[0] && !asked);  /* nothing typed yet */
    e.call = "K1ABC";
    e.mode = "FT8";
    e.freq_hz = 102100000;
    CHECK(qso_needed_line(&e, out, sizeof out) == 0 && !asked);     /* no ham band */
    e.freq_hz = 14074000;
    e.grid = "FN42";
    e.dxcc = 291;
    CHECK(qso_needed_line(&e, out, sizeof out) == 10 && !strcmp(out, "new entity"));
    CHECK(asked == 1 && !strcmp(a_call, "K1ABC") && !strcmp(a_band, "20M") && !strcmp(a_mode, "FT8"));
    CHECK(a_path == NEEDED_PATH_DIRECT && !a_lang && a_x.dxcc == 291 && !strcmp(a_x.grid, "FN42") && !a_x.state_sure);
    e.state = "MA";
    e.prop_mode = "RPT";
    qso_needed_line(&e, out, sizeof out);
    CHECK(a_path == NEEDED_PATH_REPEATER && a_x.state_sure);
    CHECK(qso_needed_path("INTERNET") == NEEDED_PATH_HOTSPOT && qso_needed_path("SAT") == NEEDED_PATH_SATELLITE &&
          qso_needed_path("") == NEEDED_PATH_DIRECT && qso_needed_path(0) == NEEDED_PATH_DIRECT);
    CHECK(!strcmp(qso_needed_band(146520000), "2M") && !strcmp(qso_needed_band(446000000), "70CM") && !qso_needed_band(0));
    word = "\xe7\xb5\x8c\xe8\xb7\xaf";
    qso_needed_line(&e, out, sizeof out);
    CHECK(a_lang == 1);
    CHECK(qso_needed_line(&e, out, 0) == 0 && qso_needed_line(0, out, sizeof out) == 0);
    printf("test_qso_needed %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
