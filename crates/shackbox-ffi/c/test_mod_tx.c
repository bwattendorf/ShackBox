/* Host check of the library-only modulators added 2026-12-21 (branch
 * cloud/settings-tx-matrix), called the way firmware would: memory lent
 * by the caller, frequency samples (Q15 of 4000 Hz, 24 kHz) read 3 at a
 * time as the frequency path's tx_sample takes them.
 *   G3RUH 9600: sbx_g3ruh_tx_* -> sbx_g3ruh_push (our receiver) -> frame
 *   FX.25:      sbx_fx25_tx_*  -> sbx_aprs_rx_samples (a PLAIN AX.25
 *               receiver must still read FX.25) -> TNC2 text
 *   IL2P:       sbx_il2p_tx_*  -> length, deviation, handle checks
 * Nothing here keys anything.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_aprs.h"
#include "shackbox_fx25.h"
#include "shackbox_g3ruh.h"
#include "shackbox_il2p.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint64_t mem_a[4096 / 8], mem_b[4096 / 8];      /* 8-byte aligned */

static void put_addr(uint8_t *o, const char *call, int ssid, int last)
{
    for (int k = 0; k < 6; k++)
        o[k] = (uint8_t)((k < (int)strlen(call) ? call[k] : ' ') << 1);
    o[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0));
}

/* W1BAW-9>APZ705:<info> */
static int ui(uint8_t *f, const char *info)
{
    put_addr(f, "APZ705", 0, 0);
    put_addr(f + 7, "W1BAW", 9, 1);
    f[14] = 0x03;
    f[15] = 0xF0;
    memcpy(f + 16, info, strlen(info));
    return 16 + (int)strlen(info);
}

static char heard[256];
static int nheard;
static void on_frame(const char *tnc2, int len)
{
    (void)len;
    snprintf(heard, sizeof heard, "%s", tnc2);
    nheard++;
}

int main(void)
{
    uint8_t f[300];
    int16_t s[3];
    int n, total, peak;

    /* -- G3RUH */
    CHECK(sbx_g3ruh_tx_bytes() > 0 && sbx_g3ruh_tx_bytes() <= sizeof mem_a);
    CHECK(sbx_g3ruh_tx_init(mem_a, 8, 24000, 3000, 24, 4) == 0);          /* too small */
    CHECK(sbx_g3ruh_tx_init((char *)mem_a + 4, sizeof mem_a - 4, 24000, 3000, 24, 4) == 0); /* misaligned */
    CHECK(sbx_g3ruh_tx_init(mem_a, sizeof mem_a, 12000, 3000, 24, 4) == 0); /* rate */
    CHECK(sbx_g3ruh_tx_send(mem_a, f, 10) == 0);                           /* not a handle now */
    CHECK(sbx_g3ruh_tx_init(mem_a, sizeof mem_a, 24000, 3000, 24, 4) == 1);
    n = ui(f, "9600 from the library");
    CHECK(sbx_g3ruh_tx_send(mem_a, f, n) == 1);
    CHECK(sbx_g3ruh_tx_busy(mem_a) == 1);
    CHECK(sbx_g3ruh_tx_send(mem_a, f, n) == 0);                            /* busy */
    CHECK(sbx_g3ruh_init(24000) == 0);
    total = 0;
    peak = 0;
    for (;;) {
        int got = sbx_g3ruh_tx_read(mem_a, s, 3);
        for (int i = 0; i < got; i++) {
            int16_t d = (int16_t)(s[i] * 5 / 8);        /* Q15 of 4000 Hz to 5 units a Hz, about */
            if (abs(s[i]) > peak)
                peak = abs(s[i]);
            sbx_g3ruh_push(&d, 1);
        }
        total += got;
        if (got < 3)
            break;
    }
    CHECK(sbx_g3ruh_tx_busy(mem_a) == 0);
    CHECK(peak > 3000 * 8 && peak < 3000 * 8.192 * 1.5);
    {
        uint8_t back[300];
        int m = sbx_g3ruh_read_frame(back, sizeof back);
        CHECK(m == n && memcmp(back, f, (size_t)n) == 0);
    }
    printf("test_mod_tx: G3RUH %d samples, peak %d\n", total, peak);

    /* -- FX.25, read by the plain AX.25 receiver */
    CHECK(sbx_fx25_tx_init(mem_b, sizeof mem_b, 3000, 30, 3) == 1);
    CHECK(sbx_il2p_tx_send(mem_b, f, n, 1) == -5);                         /* FX.25 handle, IL2P call */
    n = ui(f, "FX.25 from the library");
    CHECK(sbx_fx25_tx_send(mem_b, f, n, 7) == -1);                         /* no such check count */
    CHECK(sbx_fx25_tx_send(mem_b, f, 3, 16) == -3);                        /* too short */
    {
        int bytes = sbx_fx25_tx_send(mem_b, f, n, 16);
        CHECK(bytes > n);
        sbx_aprs_rx_start();
        sbx_aprs_on_frame(on_frame);
        total = 0;
        for (;;) {
            int got = sbx_fx25_tx_read(mem_b, s, 3);
            int16_t d[3];
            for (int i = 0; i < got; i++)
                d[i] = (int16_t)(s[i] * 5 / 8);
            sbx_aprs_rx_samples(d, got);
            total += got;
            if (got < 3)
                break;
        }
        CHECK(total == (30 + 3 + bytes) * 8 * 20);
        CHECK(nheard == 1 && strstr(heard, "W1BAW-9>APZ705") && strstr(heard, "FX.25 from the library"));
        printf("test_mod_tx: FX.25 %d bytes, heard \"%s\"\n", bytes, heard);
    }

    /* -- IL2P */
    CHECK(sbx_il2p_tx_init(mem_b, sizeof mem_b, 400, 30, 2) == 0);        /* deviation */
    CHECK(sbx_il2p_tx_read(mem_b, s, 3) == 0);                             /* not a handle */
    CHECK(sbx_il2p_tx_init(mem_b, sizeof mem_b, 2500, 30, 2) == 1);
    CHECK(sbx_fx25_tx_busy(mem_b) == 0);                                   /* IL2P handle, FX.25 call */
    n = ui(f, "IL2P from the library");
    {
        int bytes = sbx_il2p_tx_send(mem_b, f, n, 1);
        CHECK(bytes == sbx_il2p_encode(f, n, 1, (uint8_t *)mem_a, sizeof mem_a));
        total = 0;
        peak = 0;
        while ((n = sbx_il2p_tx_read(mem_b, s, 3)) > 0) {
            for (int i = 0; i < n; i++)
                if (abs(s[i]) > peak)
                    peak = abs(s[i]);
            total += n;
        }
        CHECK(total == (30 + 2 + bytes) * 8 * 20);
        CHECK(peak <= 2500 * 32768 / 4000 && peak > 2500 * 32768 / 4000 * 99 / 100);
        CHECK(sbx_il2p_tx_busy(mem_b) == 0);
    }

    if (fails) {
        printf("test_mod_tx: %d failed\n", fails);
        return 1;
    }
    printf("test_mod_tx: all passed\n");
    return 0;
}
