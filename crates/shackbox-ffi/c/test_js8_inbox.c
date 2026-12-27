/* Host check of the JS8 inbox/relay C interface (crates/js8 inbox.rs,
 * sbx_js8_inbox_*): store a MSG / MSG TO:, a QUERY, a relay, delivery
 * text, the card file round trip and a damaged file, and a bad work area.
 * Made-up Q-prefix calls only.
 *   make -C crates/shackbox-ffi/c test_js8_inbox && ./test_js8_inbox */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_js8.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    CHECK(offsetof(struct sbx_js8_note, to) == 0);
    CHECK(offsetof(struct sbx_js8_note, from) == 17);
    CHECK(offsetof(struct sbx_js8_action, kind) == 0);

    uint32_t bytes = sbx_js8_inbox_bytes();
    CHECK(bytes > 0);
    void *mem = malloc(bytes);
    CHECK(mem != NULL);

    /* A bad (uninitialised) area is refused. */
    CHECK(sbx_js8_inbox_count(mem) == -9);

    CHECK(sbx_js8_inbox_init(mem, bytes) == 0);
    CHECK(sbx_js8_inbox_init(mem, 4) == -2);        /* too small */
    CHECK(sbx_js8_inbox_init(NULL, bytes) == -1);
    CHECK(sbx_js8_inbox_count(mem) == 0);

    /* A note for a third station. */
    struct sbx_js8_action a;
    int k = sbx_js8_inbox_handle(mem, "Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC MEET AT NOON", 42, &a);
    CHECK(k == SBX_JS8_INBOX_STORED);
    CHECK(a.kind == SBX_JS8_INBOX_STORED && a.index == 0);
    CHECK(sbx_js8_inbox_count(mem) == 1);

    struct sbx_js8_note n;
    CHECK(sbx_js8_inbox_get(mem, 0, &n) == 0);
    CHECK(strcmp(n.to, "Q3CCC") == 0);
    CHECK(strcmp(n.from, "Q1AAA") == 0);
    CHECK(strcmp(n.body, "MEET AT NOON") == 0);
    CHECK(n.utc_s == 42);
    CHECK((n.flags & 1) == 0);
    CHECK(sbx_js8_inbox_get(mem, 9, &n) == -1);     /* no such note */

    /* Delivery text, then mark it delivered. */
    char buf[160];
    int len = sbx_js8_inbox_deliver(mem, 0, buf, sizeof buf);
    CHECK(len > 0 && strcmp(buf, "Q3CCC MSG MEET AT NOON") == 0);
    CHECK(sbx_js8_inbox_deliver(mem, 0, buf, 4) == -1);   /* no room */
    sbx_js8_inbox_mark(mem, 0);
    CHECK(sbx_js8_inbox_get(mem, 0, &n) == 0 && (n.flags & 1) == 1);

    /* A query names the station that asked; not for us is ignored. */
    k = sbx_js8_inbox_handle(mem, "Q2BBB", "Q3CCC: Q2BBB QUERY MSGS?", 50, &a);
    CHECK(k == SBX_JS8_INBOX_QUERY && strcmp(a.call, "Q3CCC") == 0);
    k = sbx_js8_inbox_handle(mem, "Q2BBB", "Q1AAA: Q9ZZZ MSG NOT OURS", 51, &a);
    CHECK(k == SBX_JS8_INBOX_IGNORE);

    /* A relay hands back the text to send on. */
    k = sbx_js8_inbox_handle(mem, "Q2BBB", "Q1AAA: Q2BBB> Q3CCC PASS IT ON", 52, &a);
    CHECK(k == SBX_JS8_INBOX_RELAY && strcmp(a.text, "Q3CCC PASS IT ON") == 0);
    CHECK(sbx_js8_inbox_count(mem) == 1);           /* a relay stores nothing */

    /* Save, then load into a fresh inbox. */
    uint32_t sl = sbx_js8_inbox_save_len(mem);
    CHECK(sl > 0);
    uint8_t file[8192];
    uint32_t wrote = sbx_js8_inbox_save(mem, file, sizeof file);
    CHECK(wrote == sl);

    void *mem2 = malloc(bytes);
    CHECK(sbx_js8_inbox_init(mem2, bytes) == 0);
    CHECK(sbx_js8_inbox_load(mem2, file, wrote) == 1);
    CHECK(sbx_js8_inbox_count(mem2) == 1);
    CHECK(sbx_js8_inbox_get(mem2, 0, &n) == 0 && strcmp(n.body, "MEET AT NOON") == 0);
    CHECK((n.flags & 1) == 1);

    /* A damaged file loads as empty. */
    file[0] ^= 0xFF;
    CHECK(sbx_js8_inbox_load(mem2, file, wrote) == 0);
    CHECK(sbx_js8_inbox_count(mem2) == 0);

    sbx_js8_inbox_clear(mem);
    CHECK(sbx_js8_inbox_count(mem) == 0);
    sbx_js8_inbox_done(mem);
    CHECK(sbx_js8_inbox_count(mem) == -9);          /* done: refused again */

    free(mem);
    free(mem2);
    if (fails == 0)
        printf("test_js8_inbox: all %d checks passed\n", 40);
    else
        printf("test_js8_inbox: %d checks, %d failed\n", 40, fails);
    return fails ? 1 : 0;
}
