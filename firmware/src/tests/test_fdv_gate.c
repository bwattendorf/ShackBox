/* modes/fdv_gate.h (#107, 2026-12-23 review): FreeDV's modem open is
 * not tried again at once after a refused or failed one (fdv.c tried it
 * every batch), and the wait works across the millisecond clock's wrap. */
#include "host.h"
#include "fdv_gate.h"

int main(void)
{
    struct fdv_gate g = { 0, 0 };

    CHECK(fdv_gate_due(&g, 0));         /* never failed: at once */
    CHECK(fdv_gate_due(&g, 123456));
    fdv_gate_failed(&g, 1000);
    CHECK(!fdv_gate_due(&g, 1000));     /* not the next batch (125 ms later) */
    CHECK(!fdv_gate_due(&g, 1125));
    CHECK(!fdv_gate_due(&g, 1000 + FDV_RETRY_MS - 1));
    CHECK(fdv_gate_due(&g, 1000 + FDV_RETRY_MS));
    fdv_gate_failed(&g, 1000 + FDV_RETRY_MS);           /* failed again: wait again */
    CHECK(!fdv_gate_due(&g, 1000 + FDV_RETRY_MS + 125));
    fdv_gate_ok(&g);                    /* opened: no wait for the next change of mode */
    CHECK(fdv_gate_due(&g, 1000 + FDV_RETRY_MS + 125));
    /* across the clock's wrap */
    fdv_gate_failed(&g, 0xFFFFFF00u);
    CHECK(!fdv_gate_due(&g, 0x00000010u));
    CHECK(fdv_gate_due(&g, 0xFFFFFF00u + FDV_RETRY_MS));
    /* the open room covers freedv_open's ~220 KB (700D) */
    CHECK(FDV_OPEN_ROOM >= 220u * 1024u);
    return check_done("test_fdv_gate");
}
