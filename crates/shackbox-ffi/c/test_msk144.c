/* Host test of the MSK144 C interface: build a burst with the modulator,
 * drop it into a slot, decode it back. No noise, so it is deterministic. */
#include "shackbox_msk144.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SLOT 36000
static int16_t sig[8000];
static int16_t slot[SLOT];
static int16_t slot2[60000];

int main(void) {
    /* sizing */
    int cap = sbx_msk144_tx_len(3);
    assert(cap > 0 && cap <= (int)(sizeof(sig) / sizeof(sig[0])));

    /* bad text and too-small buffer */
    int16_t tiny[10];
    assert(sbx_msk144_tx("no@good", 1, 10000, tiny, 10) == -1);
    assert(sbx_msk144_tx("CQ K1ABC FN42", 1, 10000, tiny, 10) == -2);

    /* build three frames */
    int n = sbx_msk144_tx("CQ K1ABC FN42", 3, 10000, sig, cap);
    assert(n == cap);

    /* place at sample 4000 in a quiet slot */
    memset(slot, 0, sizeof(slot));
    for (int i = 0; i < n; i++) {
        slot[4000 + i] = sig[i];
    }

    struct sbx_msk144_decode out[SBX_MSK144_MAX_DECODES];
    int found = sbx_msk144_decode(slot, SLOT, out, SBX_MSK144_MAX_DECODES);
    assert(found == 1);
    assert(strcmp(out[0].text, "CQ K1ABC FN42") == 0);
    assert(out[0].frames >= 1);
    assert(out[0].start_sample >= 3000 && out[0].start_sample <= 5000);
    printf("msk144: decoded '%s' start=%d frames=%d off=%dHz snr=%ddB\n",
           out[0].text, out[0].start_sample, out[0].frames, out[0].freq_off_hz, out[0].snr_db);

    /* two different messages in one slot */
    int na = sbx_msk144_tx("CQ K1ABC FN42", 3, 10000, sig, cap);
    (void)na;
    memset(slot2, 0, sizeof(slot2));
    for (int i = 0; i < n; i++) {
        slot2[4000 + i] = sig[i];
    }
    int nb = sbx_msk144_tx("K1ABC W9XYZ -11", 3, 10000, sig, cap);
    assert(nb == cap);
    for (int i = 0; i < nb; i++) {
        slot2[30000 + i] = sig[i];
    }
    struct sbx_msk144_decode out2[SBX_MSK144_MAX_DECODES];
    int f2 = sbx_msk144_decode(slot2, 60000, out2, SBX_MSK144_MAX_DECODES);
    assert(f2 == 2);
    int seen_a = 0, seen_b = 0;
    for (int i = 0; i < f2; i++) {
        if (strcmp(out2[i].text, "CQ K1ABC FN42") == 0) seen_a = 1;
        if (strcmp(out2[i].text, "K1ABC W9XYZ -11") == 0) seen_b = 1;
    }
    assert(seen_a && seen_b);

    printf("msk144: all C tests passed\n");
    return 0;
}
