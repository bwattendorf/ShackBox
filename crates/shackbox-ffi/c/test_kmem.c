/* Host check of the keyer memories C interface the way the ShackBox
 * contest screen would call it, then the text queued to the CW keyer.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_cw.h"
#include "shackbox_kmem.h"

int main(void)
{
    sbx_kmem_defaults();
    struct sbx_kmem_ctx c = { "N0CALL", "k1abc", "599", 19, 0, 0, "2A", "RI", 0 };
    char out[128];
    int n = sbx_kmem_expand(1, &c, SBX_KMEM_CUT_TN, out, (int)sizeof out);
    if (n != 13 || strcmp(out, "K1ABC 5NN T1N") != 0) {
        printf("FAIL kmem: %d \"%s\"\n", n, out);
        return 1;
    }
    if (sbx_kmem_set(2, "TU {CALL} {CLASS} {SECT} <BK>")) return 2;
    n = sbx_kmem_expand(2, &c, SBX_KMEM_CUT_NONE, out, (int)sizeof out);
    if (n < 0 || strcmp(out, "TU K1ABC 2A RI <BK>") != 0) return 3;
    if (sbx_kmem_set(3, "{QTH}") != -1 || sbx_kmem_set(3, "{CALL") != -2) return 4;
    c.call = 0;
    if (sbx_kmem_expand(1, &c, SBX_KMEM_CUT_TN, out, (int)sizeof out) != -3 || out[0]) return 5;
    char t[80];
    if (sbx_kmem_get(0, t, (int)sizeof t) <= 0 || strncmp(t, "CQ TEST {MYCALL}", 16) != 0) return 6;
    /* The keyer takes the whole text (nothing is keyed in this test). */
    c.call = "K1ABC";
    n = sbx_kmem_expand(2, &c, SBX_KMEM_CUT_NONE, out, (int)sizeof out);
    sbx_cw_abort();
    if (sbx_cw_send(out) != n) { printf("FAIL kmem: keyer took less\n"); return 7; }
    sbx_cw_abort();
    printf("PASS kmem: \"%s\" (%d characters) queued to the keyer, then dropped\n", out, n);
    return 0;
}
