/* Host check of the CW-skimmer DX-alert / worklist C interface the way the
 * ShackBox firmware would call it: feed made-up decoded signals (callsign,
 * DXCC entity, offset, SNR, speed, time) and check the watch-list alert,
 * new-entity alert, the rate-limit window, the ranked order and the "next"
 * walk. Receive/suggest only: nothing here tunes or keys. Struct layouts
 * are checked against the Rust side.
 *   make -C crates/shackbox-ffi/c test_skimalert && ./test_skimalert */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_skimalert.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* Layout matches the header. */
    CHECK(sizeof(struct sbx_skimalert) == 32);
    CHECK(offsetof(struct sbx_skimalert, wpm_x10) == 12);
    CHECK(offsetof(struct sbx_skimalert, dxcc) == 14);
    CHECK(offsetof(struct sbx_skimalert, kind) == 16);
    CHECK(offsetof(struct sbx_skimalert, call) == 20);
    CHECK(sizeof(struct sbx_skimalert_sig) == 28);
    CHECK(offsetof(struct sbx_skimalert_sig, dxcc) == 14);
    CHECK(offsetof(struct sbx_skimalert_sig, call) == 16);

    sbx_skimalert_watch_clear();
    sbx_skimalert_clear_worked();
    sbx_skimalert_set_window_ms(600000);
    sbx_skimalert_reset();

    struct sbx_skimalert a;

    /* Watch list. */
    CHECK(sbx_skimalert_watch_add("W1BAW") == 1);
    CHECK(sbx_skimalert_watch_add("w1baw") == 0); /* duplicate, case-folded */
    CHECK(sbx_skimalert_watch_len() == 1);
    /* Not watched, worked entity: no alert. */
    sbx_skimalert_mark_worked(291);
    CHECK(sbx_skimalert_feed("K1ABC", 291, 5000, 180, 250, 1000, &a) == 0);
    /* Watched call: a watch alert, offset carried through. */
    CHECK(sbx_skimalert_feed("W1BAW", 0, 7000, 150, 200, 2000, &a) == 1);
    CHECK(a.kind == SBX_SKIMALERT_WATCH);
    CHECK(a.offset_dhz == 7000);
    CHECK(a.snr_ddb == 150);
    CHECK(strcmp(a.call, "W1BAW") == 0);

    /* New entity (Canada = 1, not worked). */
    CHECK(sbx_skimalert_feed("VE3XYZ", 1, 8000, 120, 240, 3000, &a) == 1);
    CHECK(a.kind == SBX_SKIMALERT_NEW_ENTITY);
    CHECK(a.dxcc == 1);
    /* Same entity again within the window: suppressed. */
    CHECK(sbx_skimalert_feed("VE3AAA", 1, 8100, 130, 240, 4000, &a) == 0);
    /* After the window: alerts again. */
    CHECK(sbx_skimalert_feed("VE3AAA", 1, 8100, 130, 240, 605000, &a) == 1);

    /* Ranked worklist + next (three signals at one time). */
    sbx_skimalert_reset();
    sbx_skimalert_feed("K1AAA", 0, 5000, 100, 200, 1000, &a);
    sbx_skimalert_feed("K2BBB", 0, 6000, 250, 200, 1000, &a);
    sbx_skimalert_feed("K3CCC", 0, 7000, 180, 200, 1000, &a);
    CHECK(sbx_skimalert_rank_len() == 3);
    struct sbx_skimalert_sig s;
    CHECK(sbx_skimalert_ranked(0, 1000, &s) == 1);
    CHECK(strcmp(s.call, "K2BBB") == 0); /* strongest first */
    CHECK(sbx_skimalert_next(1000, &s) == 1 && strcmp(s.call, "K2BBB") == 0);
    CHECK(sbx_skimalert_next(1000, &s) == 1 && strcmp(s.call, "K3CCC") == 0);
    CHECK(sbx_skimalert_next(1000, &s) == 1 && strcmp(s.call, "K1AAA") == 0);
    CHECK(sbx_skimalert_next(1000, &s) == 0); /* all visited */
    sbx_skimalert_reset_visited();
    CHECK(sbx_skimalert_next(1000, &s) == 1 && strcmp(s.call, "K2BBB") == 0);

    /* NULL/bad arguments. */
    CHECK(sbx_skimalert_feed(NULL, 0, 0, 0, 0, 0, &a) == -1);
    CHECK(sbx_skimalert_feed("W1BAW", 0, 0, 0, 0, 0, NULL) == -1);
    CHECK(sbx_skimalert_watch_add(NULL) == 0);
    CHECK(sbx_skimalert_next(0, NULL) == -1);
    CHECK(sbx_skimalert_ranked(-1, 0, &s) == -1);

    if (fails) { printf("test_skimalert: %d FAILED\n", fails); return 1; }
    printf("test_skimalert: all passed\n");
    return 0;
}
