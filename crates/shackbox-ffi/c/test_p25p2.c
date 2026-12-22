/* Host test of the P25 Phase 2 follower's C interface (shackbox_p25p2.h).
 * The superframe in p25p2_frame.h was made by the crate's test-only encoder
 * (crates/p25p2 test zzdump): a made-up system (WACN 0xBB542, system 0x2F3,
 * colour code 0x2AB) with a clear call on slot 0 (talkgroup 0x1234) and an
 * encrypted call on slot 1 (talkgroup 0x4321). RECEIVE ONLY: nothing keys
 * the radio and no voice is decoded. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "shackbox_p25p2.h"
#include "p25p2_frame.h"

static int fail;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fail = 1; } } while (0)

int main(void) {
    sbx_p25p2_init();
    sbx_p25p2_set_polarity(0);
    sbx_p25p2_set_system(0xBB542, 0x2F3, 0x2AB);

    int ok = sbx_p25p2_superframe(P25P2_SUPERFRAME, (int)sizeof(P25P2_SUPERFRAME));
    CHECK(ok == 1, "superframe accepted");

    int starts = 0, ends = 0, encrypted = 0, system = 0;
    int slot0_clear = 0, slot1_enc = 0;
    struct sbx_p25p2_event ev;
    while (sbx_p25p2_event(&ev)) {
        switch (ev.kind) {
        case SBX_P25P2_EV_CALL_START:
            starts++;
            if (ev.slot == 0 && ev.group == 0x1234 && ev.flags == 0) slot0_clear = 1;
            if (ev.slot == 1 && ev.group == 0x4321 && ev.flags == 1) slot1_enc = 1;
            break;
        case SBX_P25P2_EV_CALL_END: ends++; break;
        case SBX_P25P2_EV_ENCRYPTED:
            encrypted++;
            CHECK(ev.slot == 1, "encrypted event on slot 1");
            CHECK(ev.flags == 0x84, "encrypted algid 0x84");
            CHECK(ev.kid == 0x1007, "encrypted key id 0x1007");
            break;
        case SBX_P25P2_EV_SYSTEM:
            system++;
            CHECK(ev.wacn == 0xBB542 && ev.sysid == 0x2F3 && ev.color == 0x2AB,
                  "system identity");
            break;
        default: break;
        }
    }
    CHECK(starts == 2, "two call starts");
    CHECK(slot0_clear, "slot 0 clear call start");
    CHECK(slot1_enc, "slot 1 encrypted call start");
    CHECK(encrypted >= 1, "an encrypted event");
    CHECK(system >= 1, "a system event");
    (void)ends;

    /* Pull the voice frames: 16 per slot = 32, slot1's all flagged
     * encrypted. */
    int vcount = 0, venc = 0, slot_count[2] = {0, 0};
    uint8_t bytes[9];
    int slot, enc;
    while (sbx_p25p2_voice(bytes, &slot, &enc)) {
        vcount++;
        if (slot >= 0 && slot < 2) slot_count[slot]++;
        if (enc) venc++;
    }
    CHECK(vcount == 32, "32 voice frames (16 per slot)");
    CHECK(slot_count[0] == 16 && slot_count[1] == 16, "16 voice frames per slot");
    CHECK(venc == 16, "slot 1's 16 frames flagged encrypted");

    struct sbx_p25p2_status st;
    sbx_p25p2_status(&st);
    CHECK(st.have_system == 1, "status has system");
    CHECK(st.facch_ok == 2, "two FACCH decoded");
    CHECK(st.sacch_ok == 2, "two SACCH decoded");
    CHECK(st.crc_bad == 0 && st.rs_bad == 0, "no FEC failures");
    CHECK(st.voice_frames == 32, "status counts 32 voice frames");

    if (fail) { printf("test_p25p2: FAILED\n"); return 1; }
    printf("test_p25p2: ok\n");
    return 0;
}
