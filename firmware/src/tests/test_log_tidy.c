/* test_log_tidy: tidy's crash recovery (apps/log/log_tidy.c). Tidy is: write
 * LOG.NEW, rename LOG.ADI -> LOG.BAK, rename LOG.NEW -> LOG.ADI. A power cut at
 * any step must leave LOG.ADI whole after recovery, so no contact is ever
 * lost. Every file present (LOG.ADI, LOG.BAK, LOG.NEW) holds every contact, so
 * the test's invariant is: whenever any file was present, LOG.ADI is present
 * after recovery. Pure: no library needed. */
#include "host.h"
#include "log_tidy.h"

/* apply the recovery actions to a file-present mask, returning the new mask */
static int apply(int present)
{
    int act = tidy_recover(present);
    int r = present;

    if (act & TDY_RENAME_NEW_TO_ADI) {
        r &= ~TDY_NEW;
        r |= TDY_ADI;
    }
    if (act & TDY_RENAME_BAK_TO_ADI) {
        r &= ~TDY_BAK;
        r |= TDY_ADI;
    }
    if (act & TDY_DELETE_NEW)
        r &= ~TDY_NEW;
    return r;
}

int main(void)
{
    /* every possible set of files present: if any file was there, LOG.ADI is
     * there after recovery (so a log that existed is never lost) */
    for (int present = 1; present < 8; present++) {
        int after = apply(present);

        CHECK(after & TDY_ADI);                 /* LOG.ADI whole again */
        CHECK_EQ(tidy_adi_after(present), 1);
    }
    /* nothing present: still nothing (an empty card, not a loss) */
    CHECK_EQ(apply(0), 0);
    CHECK_EQ(tidy_adi_after(0), 0);

    /* the exact cut points of a tidy, in order */
    /* S1 cut: LOG.NEW written, ADI still old -> keep ADI, drop the stray NEW */
    CHECK_EQ(apply(TDY_ADI | TDY_NEW), TDY_ADI);
    /* S1 with a prior backup present too */
    CHECK_EQ(apply(TDY_ADI | TDY_NEW | TDY_BAK), TDY_ADI | TDY_BAK);
    /* S2 cut: ADI renamed to BAK, NEW not yet renamed -> finish: NEW -> ADI */
    CHECK_EQ(apply(TDY_BAK | TDY_NEW), TDY_ADI | TDY_BAK);
    /* S3 done: ADI (new) and BAK (old) */
    CHECK_EQ(apply(TDY_ADI | TDY_BAK), TDY_ADI | TDY_BAK);
    /* a lone NEW (both renames and the ADI lost) -> recover NEW -> ADI */
    CHECK_EQ(apply(TDY_NEW), TDY_ADI);
    /* a lone BAK (NEW never got written, ADI lost) -> restore BAK -> ADI */
    CHECK_EQ(apply(TDY_BAK), TDY_ADI);
    /* a normal, settled log: nothing to do */
    CHECK_EQ(apply(TDY_ADI), TDY_ADI);

    /* recovery is idempotent: running it again changes nothing */
    for (int present = 0; present < 8; present++)
        CHECK_EQ(apply(apply(present)), apply(present));

    return check_done("test_log_tidy");
}
