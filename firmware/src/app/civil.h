/* A Gregorian date as a day count (civil.c): ShackBox's POTA spots and SAT.BIN */
#ifndef CIVIL_H
#define CIVIL_H

#include <stdint.h>

/* days from 1970-01-01 to a Gregorian date */
int64_t sat_days_from_civil(int y, int m, int d);

#endif
