/* Host check of the ARDOP C interface the way the ShackBox firmware would
 * call it: place a call and take the ConReq audio; with nobody answering
 * the call fails after ten tries. Then be the called station, hear that
 * ConReq and answer it with a ConAck.
 *   make -C crates/shackbox-ffi/c test   (needs Open705's src/modes/modes.h) */
#include <stdio.h>
#include <string.h>
#include "modes.h"
#include "shackbox_ardop.h"

static int16_t conreq[12000 * 4];
static int conreq_len;

/* Send the waiting frame: returns its samples (copied to `keep` if given). */
static int send_frame(uint32_t now, int16_t *keep, int max)
{
    int16_t buf[480];
    int total = 0, n;
    if (!sbx_ardop_tx_poll(now)) return 0;
    do {
        n = sbx_ardop_tx_audio(buf, 480);
        if (keep && total + n <= max) memcpy(keep + total, buf, (size_t)n * sizeof buf[0]);
        total += n;
    } while (n == 480);
    sbx_ardop_tx_done(now + (uint32_t)(total / 12));
    return total;
}

int main(void)
{
    if (sbx_ardop_init("W1BAW", 300, 0) == 0) return 1;      /* refused */
    if (sbx_ardop_init("W1BAW", 500, 0)) return 2;
    if (sbx_ardop_connect("N0CALL", 0)) return 3;
    if (sbx_ardop_state() != SBX_ARDOP_ST_CONREQ) return 4;

    /* Nobody answers: count the ConReqs until the call fails. */
    int sent = 0, ev = 0;
    int16_t silence[240] = {0};
    for (uint32_t t = 0; t < 60000 && ev == 0; t += 20) {
        int n = send_frame(t, sent == 0 ? conreq : NULL, (int)(sizeof conreq / sizeof conreq[0]));
        if (n) {
            if (sent == 0) conreq_len = n;
            sent++;
            t += (uint32_t)(n / 12);
        }
        sbx_ardop_rx_push(silence, 240, t);
        ev = sbx_ardop_event();
    }
    if (sent != 10 || ev != SBX_ARDOP_EV_CONNECT_FAILED || conreq_len < 12000) {
        printf("FAIL: %d ConReqs, event %d, %d samples\n", sent, ev, conreq_len);
        return 5;
    }

    /* The called station hears the ConReq and answers. */
    if (sbx_ardop_init("N0CALL", 2000, 0)) return 6;
    uint32_t t = 100000;
    for (int k = 0; k < 10; k++, t += 20) sbx_ardop_rx_push(silence, 240, t);
    for (int i = 0; i < conreq_len; i += 240, t += 20) {
        int m = conreq_len - i < 240 ? conreq_len - i : 240;
        sbx_ardop_rx_push(conreq + i, m, t);
    }
    for (int k = 0; k < 20; k++, t += 20) sbx_ardop_rx_push(silence, 240, t);
    int type = 0, q = 0, snr = 0, off = 0;
    sbx_ardop_rx_last(&type, &q, &snr, &off);
    char who[12];
    int len = sbx_ardop_remote(who, sizeof who);
    int ack = send_frame(t, NULL, 0);
    if (sbx_ardop_rx_frames() != 1 || type != 0x32 || sbx_ardop_state() != SBX_ARDOP_ST_IRS_CONACK
        || len != 5 || strcmp(who, "W1BAW") || sbx_ardop_bandwidth() != 500 || ack < 3000) {
        printf("FAIL: frames %d type %#x q %d state %d remote %s bw %d ack %d\n", sbx_ardop_rx_frames(), type, q,
               sbx_ardop_state(), len ? who : "-", sbx_ardop_bandwidth(), ack);
        return 7;
    }
    sbx_ardop_abort();
    printf("PASS ardop: 10 ConReqs then failed; ConReq from %s heard (quality %d), ConAck %d samples\n", who, q, ack);
    return 0;
}
