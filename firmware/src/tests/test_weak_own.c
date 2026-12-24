/* test_weak_app.c again with WEAK_OWN_CODES=1 (the Makefile passes it to
 * apps/weak/weak_run.c too): MSK144 and FST4W, ShackBox's own codes, off
 * in JT9.BIN by default because they decode no real on-air signal, kept
 * compiled and tested here for the day a compatible code replaces them. */
#define WEAK_TEST_NAME "test_weak_own"
#include "test_weak_app.c"
