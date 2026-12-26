/* See log_tidy.h. Pure: no card, no screen, nothing keys. */
#include "log_tidy.h"

int tidy_recover(int present)
{
    if (present & TDY_ADI)
        return (present & TDY_NEW) ? TDY_DELETE_NEW : 0;    /* ADI is live */
    if (present & TDY_NEW)
        return TDY_RENAME_NEW_TO_ADI;                       /* finish the tidy */
    if (present & TDY_BAK)
        return TDY_RENAME_BAK_TO_ADI;                       /* restore the backup */
    return 0;                                               /* no log at all */
}

int tidy_adi_after(int present)
{
    int act = tidy_recover(present);

    if (present & TDY_ADI)
        return 1;
    if (act & (TDY_RENAME_NEW_TO_ADI | TDY_RENAME_BAK_TO_ADI))
        return 1;
    return 0;                                               /* nothing was present */
}
