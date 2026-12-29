/* Parks in the DX CLUSTER page's comments, and SPOT ME's one line
 * (apps/dxc/dxc_act.c): only a well-formed line of our own, never a second
 * line or a command, whatever is in the settings. */
#include <stdlib.h>
#include "host.h"
#include "../app/pota.c"
#include "../apps/dxc/dxc_act.c"

static void find(const char *c, int prog, const char *want)
{
    char r[POTA_REF_MAX + 1];

    CHECK_EQ(dxc_act_find(c, r), prog);
    CHECK_STR(r, want);
}

int main(void)
{
    char l[DXC_LINE_MAX], r[POTA_REF_MAX + 1];

    find("cq pota us-1234 tnx", POTA_PROG_POTA, "US-1234");
    find("POTA:K-0001,2fer", POTA_PROG_POTA, "K-0001");
    find("[SOTA] G/LD-001 CW", POTA_PROG_SOTA, "G/LD-001");
    find("wwff onff-0010", POTA_PROG_WWFF, "ONFF-0010");
    find("CW 25 dB 28 WPM CQ", POTA_PROG_NONE, "");
    find("FT8 -12 dB FN42", POTA_PROG_NONE, "");
    find("", POTA_PROG_NONE, "");
    find(0, POTA_PROG_NONE, "");
    find("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAUS-1234", POTA_PROG_NONE, "");
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW", "CW", POTA_PROG_POTA, "US-1234"), 32);
    CHECK_STR(l, "DX 14062.0 W1BAW CW POTA US-1234");
    CHECK(dxc_act_line(l, sizeof l, 146520000, "W1BAW/P", "FM", POTA_PROG_SOTA, "W1/AM-001") > 0);
    CHECK_STR(l, "DX 146520.0 W1BAW/P FM SOTA W1/AM-001");
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "", "CW", POTA_PROG_POTA, "US-1234"), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW\r\nBYE", "CW", POTA_PROG_POTA, "US-1234"), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW", "", POTA_PROG_POTA, "US-1234"), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW", "C W", POTA_PROG_POTA, "US-1234"), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW", "CW", POTA_PROG_POTA, ""), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 14062000, "W1BAW", "CW", POTA_PROG_POTA, "KFF-1234"), -1);
    CHECK_EQ(dxc_act_line(l, sizeof l, 10000000, "W1BAW", "CW", POTA_PROG_POTA, "US-1234"), -1);  /* WWV */
    CHECK_EQ(dxc_act_line(l, 20, 14062000, "W1BAW", "CW", POTA_PROG_POTA, "US-1234"), -1);
    CHECK_STR(l, "");
    srand(3);
    for (int i = 0; i < 100000; i++) {          /* any bytes: refused, or one plain line */
        char c[20], m[10], f[20];
        int n;

        for (int k = 0; k < 19; k++) {
            c[k] = (char)(rand() % 3 ? "W1BAW/P\r\n 0"[rand() % 11] : rand());
            f[k] = "US-1234\n "[rand() % 9];
        }
        memcpy(m, "CWSSB\r12", 9);
        c[rand() % 19] = f[7] = c[19] = f[19] = m[rand() % 9] = m[9] = 0;
        n = dxc_act_line(l, sizeof l, 14062000, c, m, POTA_PROG_POTA, f);
        CHECK(n < 0 || (!memcmp(l, "DX 14062.0 ", 11) && (int)strlen(l) == n));
        for (int k = 0; k < n; k++)
            CHECK(l[k] >= 0x20 && l[k] < 0x7F);
        CHECK(dxc_act_find(c, r) == POTA_PROG_NONE || r[0]);
    }
    return check_done("test_dxc_act");
}
