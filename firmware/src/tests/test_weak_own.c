/* test_weak_app.c again with WEAK_OWN_CODES=1 (the Makefile passes it to
 * apps/weak/weak_run.c too): FST4W, ShackBox's own code, off in JT9.BIN by
 * default because it decodes no real on-air signal, kept compiled and
 * tested here for the day a compatible code replaces it. */
#define WEAK_TEST_NAME "test_weak_own"
#include "test_weak_app.c"
