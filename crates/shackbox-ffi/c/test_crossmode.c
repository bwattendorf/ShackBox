/* Host test of the cross-mode reframing C interface: struct layout, the
 * relationship / codec tables, a DMR -> YSF DN round trip that is
 * byte-identical, and the metadata mapper. Made-up IDs and calls only. */
#include "shackbox_crossmode.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    /* struct layout agrees with crossmode_if.rs's #[repr(C)] */
    CHECK(sizeof(struct sbx_xmode_meta) == 52);
    CHECK(offsetof(struct sbx_xmode_meta, src_call) == 20);
    CHECK(offsetof(struct sbx_xmode_meta, src_call_len) == 32);
    CHECK(offsetof(struct sbx_xmode_meta, dst_call) == 36);
    CHECK(offsetof(struct sbx_xmode_meta, dst_call_len) == 48);
    CHECK(sizeof(struct sbx_xmode_loss) == 24);

    /* relationship / codec tables */
    CHECK(sbx_xmode_relationship(SBX_XMODE_DMR, SBX_XMODE_YSF_DN) == SBX_XMODE_REFRAME);
    CHECK(sbx_xmode_relationship(SBX_XMODE_NXDN, SBX_XMODE_DPMR) == SBX_XMODE_REFRAME);
    CHECK(sbx_xmode_relationship(SBX_XMODE_NXDN, SBX_XMODE_P25P1) == SBX_XMODE_TRANSCODE);
    CHECK(sbx_xmode_relationship(SBX_XMODE_DMR, SBX_XMODE_DSTAR) == SBX_XMODE_TRANSCODE);
    CHECK(sbx_xmode_relationship(SBX_XMODE_YSF_VW, SBX_XMODE_P25P1) == SBX_XMODE_TRANSCODE);
    CHECK(sbx_xmode_relationship(99, 0) == -1);

    CHECK(sbx_xmode_codec(SBX_XMODE_DMR) == SBX_XCODEC_AMBE2PLUS_HALF);
    CHECK(sbx_xmode_codec(SBX_XMODE_P25P1) == SBX_XCODEC_IMBE);
    CHECK(sbx_xmode_codec(SBX_XMODE_M17) == SBX_XCODEC_CODEC2_3200);
    CHECK(sbx_xmode_frame_len(SBX_XCODEC_AMBE2PLUS_HALF) == 9);
    CHECK(sbx_xmode_frame_len(SBX_XCODEC_IMBE) == 18);
    CHECK(sbx_xmode_frames_per_group(SBX_XMODE_DMR) == 18);
    CHECK(sbx_xmode_frames_per_group(SBX_XMODE_YSF_DN) == 5);

    /* open refuses a transcode pair */
    CHECK(sbx_xmode_open(SBX_XMODE_NXDN, SBX_XMODE_P25P1) == -2);
    CHECK(sbx_xmode_pending() == -1); /* nothing open */

    /* DMR -> YSF DN round trip, byte-identical */
    CHECK(sbx_xmode_open(SBX_XMODE_DMR, SBX_XMODE_YSF_DN) == 0);
    uint8_t orig[18][9];
    for (int i = 0; i < 18; i++) {
        for (int j = 0; j < 9; j++) {
            orig[i][j] = (uint8_t)(i * 9 + j + 1);
        }
        CHECK(sbx_xmode_push(orig[i], 9) == 0);
    }
    /* drain YSF groups of 5, then flush the last 3 */
    uint8_t out[32 * 9];
    uint8_t ysf[18][9];
    int got = 0;
    int n;
    while ((n = sbx_xmode_take_group(out, (int)sizeof(out))) > 0) {
        CHECK(n == 5);
        for (int k = 0; k < n && got < 18; k++) {
            memcpy(ysf[got++], out + k * 9, 9);
        }
    }
    n = sbx_xmode_flush(out, (int)sizeof(out));
    CHECK(n == 3);
    for (int k = 0; k < n && got < 18; k++) {
        memcpy(ysf[got++], out + k * 9, 9);
    }
    CHECK(got == 18);
    for (int i = 0; i < 18; i++) {
        CHECK(memcmp(orig[i], ysf[i], 9) == 0);
    }

    /* back YSF DN -> DMR: one group of 18 */
    CHECK(sbx_xmode_open(SBX_XMODE_YSF_DN, SBX_XMODE_DMR) == 0);
    for (int i = 0; i < 18; i++) {
        CHECK(sbx_xmode_push(ysf[i], 9) == 0);
    }
    n = sbx_xmode_take_group(out, (int)sizeof(out));
    CHECK(n == 18);
    for (int i = 0; i < 18; i++) {
        CHECK(memcmp(orig[i], out + i * 9, 9) == 0);
    }

    /* wrong byte count refused */
    CHECK(sbx_xmode_push(orig[0], 8) == -2);

    /* metadata: DMR (numeric) -> YSF DN (callsign): needs a call lookup */
    CHECK(sbx_xmode_open(SBX_XMODE_DMR, SBX_XMODE_YSF_DN) == 0);
    struct sbx_xmode_meta m;
    memset(&m, 0, sizeof(m));
    m.src_id = 3112345;
    m.has_src_id = 1;
    m.dst_id = 31012;
    m.has_dst_id = 1;
    m.group = 1;
    CHECK(sbx_xmode_push_meta(&m) == 0);
    struct sbx_xmode_loss loss;
    CHECK(sbx_xmode_loss(&loss) == 0);
    CHECK(loss.need_src_call == 1);
    CHECK(loss.need_dst_call == 1);
    struct sbx_xmode_meta mapped;
    CHECK(sbx_xmode_meta(&mapped) == 0);
    CHECK(mapped.group == 1);
    CHECK(mapped.src_call_len == 0);

    /* metadata: YSF DN (callsign) -> DMR (numeric) carries the call */
    CHECK(sbx_xmode_open(SBX_XMODE_YSF_DN, SBX_XMODE_DMR) == 0);
    memset(&m, 0, sizeof(m));
    memcpy(m.src_call, "W1BAW", 5);
    m.src_call_len = 5;
    m.group = 1;
    CHECK(sbx_xmode_push_meta(&m) == 0);
    CHECK(sbx_xmode_loss(&loss) == 0);
    CHECK(loss.need_src_id == 1);

    /* null / small-buffer guards: a group must be ready for the output to
     * be touched, so fill one first */
    CHECK(sbx_xmode_open(SBX_XMODE_DMR, SBX_XMODE_YSF_DN) == 0); /* group 5 */
    CHECK(sbx_xmode_push(NULL, 9) == -2);
    for (int i = 0; i < 5; i++) {
        CHECK(sbx_xmode_push(orig[i], 9) == 0);
    }
    CHECK(sbx_xmode_take_group(NULL, 100) == -1); /* out NULL */
    CHECK(sbx_xmode_take_group(out, 4) == -1);    /* cap too small for 5x9 */
    CHECK(sbx_xmode_pending() == 5);              /* nothing consumed */
    sbx_xmode_close();
    CHECK(sbx_xmode_pending() == -1);

    if (fails == 0) {
        printf("test_crossmode: all checks passed\n");
    }
    return fails ? 1 : 0;
}
