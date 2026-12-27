/* A stand-in for shackbox-modes' audio EQ (shackbox_eq.h), for the
 * simulator, which links no Rust library. It does not filter: the real
 * curves and the microphone rule (no frequency above 0 dB) live in
 * shackbox-modes (crates/eq, sbx_eq_design_mic) and are tested on the
 * host by tests/test_mic_eq.c and the FFI's c/test_eq.c. Here a non-Flat
 * preset reports a curve so the page reads back "on", and the samples are
 * left alone. */
#include <string.h>
#include "shackbox_eq.h"

int sbx_eq_design_mic(int preset, int rate_hz, const int16_t *user_db10, struct sbx_eq *out)
{
    (void)user_db10;
    if (!out)
        return -SBX_EQ_E_ARG;
    memset(out, 0, sizeof *out);
    out->rate = rate_hz;
    out->n = preset == SBX_EQ_FLAT ? 0 : 1;     /* just enough to read as "on" */
    return 0;
}

int sbx_eq_run(struct sbx_eq *e, int16_t *buf, int n)
{
    (void)e;
    (void)buf;
    (void)n;
    return 0;                                   /* the simulator does not filter */
}

void sbx_eq_reset(struct sbx_eq *e)
{
    if (e)
        memset(e->z, 0, sizeof e->z);
}
