/* Host test of the PSKReporter C interface (shackbox_pskreport.h).
 * Made-up call signs only. */
#include <stdio.h>
#include <string.h>
#include "shackbox_pskreport.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define T0 1766000000u

static unsigned be16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }

static int contains(const uint8_t *b, int n, const char *s)
{
    int k = (int)strlen(s);
    for (int i = 0; i + k <= n; i++)
        if (memcmp(b + i, s, (size_t)k) == 0)
            return 1;
    return 0;
}

int main(void)
{
    uint8_t out[SBX_PSK_REP_MAX_DATAGRAM];
    sbx_psk_rep_stats_t st;

    sbx_psk_rep_init(4242);
    CHECK(sbx_psk_rep_enabled() == 0);
    CHECK(sbx_psk_rep_due_in(0) == -1);
    CHECK(sbx_psk_rep_add(0, "K1ABC", NULL, 14074000, SBX_PSK_REP_FT8, -10, T0) == -1);
    CHECK(sbx_psk_rep_poll(5000, T0, out, sizeof out) == 0);

    CHECK(sbx_psk_rep_set_station("N0CALL", "FN4", NULL, "ShackBox 0.1.0") == -4);
    CHECK(sbx_psk_rep_set_station("<...>", "FN42", NULL, "ShackBox 0.1.0") == -3);
    CHECK(sbx_psk_rep_set_station(NULL, "FN42", NULL, "ShackBox 0.1.0") == -10);
    CHECK(sbx_psk_rep_set_station("n0call", "fn42hn", NULL, "ShackBox 0.1.0") == 0);

    sbx_psk_rep_enable(1, 0);
    CHECK(sbx_psk_rep_enabled() == 1);
    int due = sbx_psk_rep_due_in(0);
    CHECK(due >= 60 && due <= 300);
    CHECK(sbx_psk_rep_add(0, "K1ABC", "FN31", 14074000, SBX_PSK_REP_FT8, -10, T0) == 0);
    CHECK(sbx_psk_rep_add(1, "K1ABC", NULL, 14075000, SBX_PSK_REP_FT8, -11, T0) == -7);
    CHECK(sbx_psk_rep_add(1, "<...>", NULL, 14075000, SBX_PSK_REP_FT8, -11, T0) == -3);
    CHECK(sbx_psk_rep_add(1, "K2ABC", NULL, 14075000, 99, -11, T0) == -9);
    CHECK(sbx_psk_rep_add(1, "K2ABC", NULL, 0, SBX_PSK_REP_FT8, -11, T0) == -5);
    CHECK(sbx_psk_rep_add(1, "K2ABC", NULL, 14075000, SBX_PSK_REP_FT8, -11, 100) == -6);
    CHECK(sbx_psk_rep_add(1, "K2ABC", "ZZ", 14075000, SBX_PSK_REP_FT8, -11, T0) == -4);
    CHECK(sbx_psk_rep_add(2, "K2ABC", "", 7038000, SBX_PSK_REP_CW, SBX_PSK_REP_NO_SNR, T0 + 2) == 0);

    /* nothing before it is due; then one datagram */
    CHECK(sbx_psk_rep_poll(due - 1, T0 + 50, out, sizeof out) == 0);
    CHECK(sbx_psk_rep_poll(due, T0 + 60, out, 20) == -11);
    int n = sbx_psk_rep_poll(due, T0 + 60, out, sizeof out);
    CHECK(n > 16);
    if (n > 16) {
        CHECK(be16(out) == 10);
        CHECK((int)be16(out + 2) == n);
        CHECK(contains(out, n, "N0CALL"));
        CHECK(contains(out, n, "FN42hn"));
        CHECK(contains(out, n, "ShackBox 0.1.0"));
        CHECK(contains(out, n, "K1ABC"));
        CHECK(contains(out, n, "K2ABC"));
        CHECK(contains(out, n, "FT8"));
        CHECK(contains(out, n, "CW"));
    }
    /* next one no sooner than five minutes */
    CHECK(sbx_psk_rep_add(due + 1, "K3ABC", NULL, 14074500, SBX_PSK_REP_FT8, 3, T0 + 75) == 0);
    for (uint32_t m = (uint32_t)due + 1; m < (uint32_t)due + 300; m++)
        CHECK(sbx_psk_rep_poll(m, T0 + m, out, sizeof out) == 0);
    int d2 = sbx_psk_rep_due_in((uint32_t)due + 300);
    CHECK(d2 >= 0 && d2 <= 60);

    CHECK(sbx_psk_rep_stats(&st) == 0);
    CHECK(st.accepted == 3 && st.queued == 1 && st.duplicates == 1 && st.datagrams == 1 && st.sent_records == 2);
    CHECK(sbx_psk_rep_stats(NULL) == -10);

    sbx_psk_rep_enable(0, (uint32_t)due + 300);
    CHECK(sbx_psk_rep_stats(&st) == 0 && st.queued == 0);

    char g[7];
    CHECK(sbx_psk_rep_grid_from_e6(42360000, -71060000, 6, g) == 0 && strcmp(g, "FN42li") == 0);
    CHECK(sbx_psk_rep_grid_from_e6(42360000, -71060000, 4, g) == 0 && strcmp(g, "FN42") == 0);
    CHECK(sbx_psk_rep_grid_from_e6(42360000, -71060000, 5, g) == -4);
    CHECK(sbx_psk_rep_grid_from_e6(42360000, -71060000, 6, NULL) == -10);

    if (failures) {
        printf("test_pskreport: %d failed\n", failures);
        return 1;
    }
    printf("test_pskreport: ok\n");
    return 0;
}
