/* Host test of the dPMR C interface: struct layout, the channel code
 * helper, and that noise gives no events. (A whole call through the C
 * functions is decoded in tests/dpmr_e2e.rs, which has the test encoder.) */
#include "shackbox_dpmr.h"
#include <stddef.h>
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    CHECK(sizeof(struct sbx_dpmr_event) == 132);
    CHECK(offsetof(struct sbx_dpmr_event, called) == 48);
    CHECK(offsetof(struct sbx_dpmr_event, status) == 80);
    CHECK(offsetof(struct sbx_dpmr_event, raw) == 84);
    CHECK(offsetof(struct sbx_dpmr_event, tch) == 93);
    CHECK(sizeof(struct sbx_dpmr_counts) == 32);

    CHECK(sbx_dpmr_cc_for_freq(446003125u, 1) == 0);
    CHECK(sbx_dpmr_cc_for_freq(446009375u, 1) == 1);
    CHECK(sbx_dpmr_cc_for_freq(146012500u, 0) == 2);
    CHECK(sbx_dpmr_cc_for_freq(146001000u, 0) == -1);

    CHECK(sbx_dpmr_init() == 0);
    /* 10 s of pseudo-random discriminator noise: no events. */
    static int16_t buf[2400];
    uint32_t s = 12345;
    int events = 0;
    struct sbx_dpmr_event ev;
    for (int blk = 0; blk < 100; blk++) {
        for (int i = 0; i < 2400; i++) {
            s = s * 1103515245u + 12345u;
            buf[i] = (int16_t)((int)((s >> 16) & 0x3FFF) - 0x2000);
        }
        sbx_dpmr_push(buf, 2400);
        while (sbx_dpmr_read(&ev)) events++;
    }
    CHECK(events == 0);
    sbx_dpmr_push(NULL, 10);
    CHECK(sbx_dpmr_read(NULL) == 0);
    struct sbx_dpmr_counts c;
    sbx_dpmr_counts(&c);
    CHECK(c.dropped == 0);

    if (fails) { printf("test_dpmr: %d failed\n", fails); return 1; }
    printf("test_dpmr: ok (layout, channel codes, 10 s of noise: no events)\n");
    return 0;
}
