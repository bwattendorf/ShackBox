/* Host check of the tone squelch C interface the way the ShackBox
 * firmware would call it: a CTCSS tone made here with sin() at 8 kHz in
 * 80-sample blocks, then the library's own CTCSS and DCS generators fed
 * back to its detectors (DCS 023 normal, read also as 047 inverted, then
 * the turn-off code), and the refusals.
 *   make -C crates/shackbox-ffi/c test */
#include <math.h>
#include <stdio.h>
#include "shackbox_tonesq.h"

#define FAIL(n) do { printf("test_tonesq: fail %d\n", n); return n; } while (0)

static int16_t buf[48000];

int main(void)
{
    if (sbx_tonesq_ctcss_count() != 50 || sbx_tonesq_dcs_count() != 104) FAIL(1);
    if (sbx_tonesq_ctcss_dhz(0) != 670 || sbx_tonesq_ctcss_dhz(49) != 2541) FAIL(2);
    if (sbx_tonesq_ctcss_dhz(50) != -1 || sbx_tonesq_ctcss_dhz(-1) != -1) FAIL(3);
    if (sbx_tonesq_dcs_code(0) != 023 || sbx_tonesq_dcs_code(103) != 0754) FAIL(4);
    if (sbx_tonesq_dcs_code(104) != -1) FAIL(5);
    if (sbx_tonesq_ctcss_init(4000) != -1 || sbx_tonesq_dcs_init(200000) != -1) FAIL(6);
    if (sbx_tonesq_ctcss_tone() != -1 || sbx_tonesq_dcs_detected(0) != -1) FAIL(7);

    /* 100.0 Hz made here; 2 s at 8 kHz; must be found within 250 ms. */
    if (sbx_tonesq_ctcss_init(8000) != 0) FAIL(8);
    int found_ms = -1;
    for (int b = 0; b < 200; b++) {
        int16_t x[80];
        for (int i = 0; i < 80; i++)
            x[i] = (int16_t)(3000.0 * sin(2.0 * M_PI * 100.0 * (b * 80 + i) / 8000.0));
        sbx_tonesq_ctcss_push(x, 80);
        int t = sbx_tonesq_ctcss_tone();
        if (t >= 0 && sbx_tonesq_ctcss_dhz(t) != 1000) FAIL(9);
        if (t >= 0 && found_ms < 0) found_ms = (b + 1) * 10;
    }
    if (found_ms < 0 || found_ms > 250) FAIL(10);

    /* The library's encoder at 24 kHz, 167.9 Hz, then its reverse burst. */
    if (sbx_tonesq_ctcss_tx_init(24000, 1500, 3000) != -1) FAIL(11);
    if (sbx_tonesq_ctcss_tx_init(24000, 1679, 3000) != 0) FAIL(12);
    if (sbx_tonesq_ctcss_init(24000) != 0) FAIL(13);
    sbx_tonesq_ctcss_tx_fill(buf, 24000);
    sbx_tonesq_ctcss_push(buf, 24000);
    int t = sbx_tonesq_ctcss_tone();
    if (t < 0 || sbx_tonesq_ctcss_dhz(t) != 1679) FAIL(14);
    sbx_tonesq_ctcss_tx_reverse();
    sbx_tonesq_ctcss_tx_fill(buf, 24000 * SBX_TONESQ_REVERSE_MS / 1000);
    sbx_tonesq_ctcss_push(buf, 24000 * SBX_TONESQ_REVERSE_MS / 1000);
    if (sbx_tonesq_ctcss_tone() != -1) FAIL(15);

    /* DCS 023 normal at 16 kHz, searched. */
    if (sbx_tonesq_dcs_tx_init(16000, 01000, 0, 4000) != -1) FAIL(16);
    if (sbx_tonesq_dcs_tx_init(16000, 023, 0, 4000) != 0) FAIL(17);
    if (sbx_tonesq_dcs_init(16000) != 0) FAIL(18);
    sbx_tonesq_dcs_tx_fill(buf, 16000);
    sbx_tonesq_dcs_push(buf, 16000);
    int inv = -1;
    if (sbx_tonesq_dcs_detected(&inv) != 023 || inv != 0) FAIL(19);
    /* The same stream is 047 inverted. */
    if (sbx_tonesq_dcs_set_target(047, 1) != 0) FAIL(20);
    if (sbx_tonesq_dcs_set_target(01000, 0) != -1) FAIL(21);
    sbx_tonesq_dcs_tx_fill(buf, 16000);
    sbx_tonesq_dcs_push(buf, 16000);
    if (sbx_tonesq_dcs_detected(&inv) != 047 || inv != 1) FAIL(22);
    /* Turn-off code closes it. */
    sbx_tonesq_dcs_tx_turn_off();
    sbx_tonesq_dcs_tx_fill(buf, 16 * SBX_TONESQ_TURN_OFF_MS);
    sbx_tonesq_dcs_push(buf, 16 * SBX_TONESQ_TURN_OFF_MS);
    if (sbx_tonesq_dcs_detected(0) != -1) FAIL(23);

    /* FM frequency path: 24 kHz Q15-of-4000-Hz samples at a sub-audible
     * deviation, fed straight back to the detectors. */
    if (sbx_tonesq_fm_rate() != 24000 || sbx_tonesq_fm_default_dev_dhz() != 7500) FAIL(24);
    if (sbx_tonesq_ctcss_fm_init(1000, 0) != -1) FAIL(25);        /* no deviation */
    if (sbx_tonesq_ctcss_fm_init(1500, 7500) != -1) FAIL(26);     /* not a tone */
    if (sbx_tonesq_ctcss_fm_init(1000, 7500) != 0) FAIL(27);      /* 100.0 Hz, 750 Hz dev */
    sbx_tonesq_ctcss_tx_fill(buf, 24000);
    /* 750 Hz deviation = 750 * 32768/4000 = 6144 peak. */
    int peak = 0;
    for (int i = 0; i < 24000; i++) {
        int v = buf[i] < 0 ? -buf[i] : buf[i];
        if (v > peak) peak = v;
    }
    if (peak < 6100 || peak > 6200) FAIL(28);
    if (sbx_tonesq_ctcss_init(24000) != 0) FAIL(29);
    sbx_tonesq_ctcss_push(buf, 24000);
    t = sbx_tonesq_ctcss_tone();
    if (t < 0 || sbx_tonesq_ctcss_dhz(t) != 1000) FAIL(30);

    if (sbx_tonesq_dcs_fm_init(01000, 0, 7500) != -1) FAIL(31);   /* code out of range */
    if (sbx_tonesq_dcs_fm_init(023, 0, 7500) != 0) FAIL(32);
    if (sbx_tonesq_dcs_init(24000) != 0) FAIL(33);
    sbx_tonesq_dcs_tx_fill(buf, 24000);
    sbx_tonesq_dcs_push(buf, 24000);
    if (sbx_tonesq_dcs_detected(0) != 023) FAIL(34);

    printf("test_tonesq: ok (CTCSS 100.0 Hz found in %d ms; FM peak %d)\n", found_ms, peak);
    return 0;
}
