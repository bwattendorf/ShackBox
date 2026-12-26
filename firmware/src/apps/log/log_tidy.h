/* LOG.BIN's tidy and its crash recovery. Tidy rewrites the one logbook with
 * only the winning revisions (docs/LOGGING_DESIGN.md C1.1): write LOG.NEW,
 * check it, rename LOG.ADI -> LOG.BAK and LOG.NEW -> LOG.ADI. Nothing is ever
 * rewritten in place, so a power cut at any step leaves at least one file that
 * holds every contact. This header is the pure recovery decision: given which
 * of the three files exist at start-up, what to rename or remove so the log
 * (LOG.ADI) is whole again, losing no contact. Host-tested
 * (tests/test_log_tidy.c). */
#ifndef LOG_TIDY_H
#define LOG_TIDY_H

/* which files are on the card (a bitmask) */
enum {
    TDY_ADI = 1,                /* LOG.ADI  */
    TDY_BAK = 2,                /* LOG.BAK  */
    TDY_NEW = 4,                /* LOG.NEW  */
};

/* what recovery must do (a bitmask) */
enum {
    TDY_RENAME_NEW_TO_ADI = 1,  /* finish an interrupted tidy */
    TDY_RENAME_BAK_TO_ADI = 2,  /* restore the backup (no NEW to finish) */
    TDY_DELETE_NEW = 4,         /* a stray NEW while ADI is already whole */
};

/* Given the files present (a TDY_* mask), the actions (a TDY_RENAME/DELETE
 * mask) that leave LOG.ADI present and whole. If any file was present, LOG.ADI
 * is present afterwards, so no contact is lost: LOG.ADI (old), LOG.NEW (the
 * winning revisions) and LOG.BAK (old) each hold every contact. */
int tidy_recover(int present);

/* 1 if, after tidy_recover's actions, LOG.ADI will be present (a log exists). */
int tidy_adi_after(int present);

#endif
