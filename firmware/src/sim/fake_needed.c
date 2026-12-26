/* The simulator's stand-in for the needed-flags module (app/needed.c). The
 * simulator does not link the award-rules engine (crates/needed, the
 * sbx_needed_* interface), so the flags are simply OFF here: every list
 * renders with no mark, exactly as on a radio where the operator has not
 * turned "needed flags" on. The pages still draw; only the flags are faked,
 * as sim/fake_qso.c fakes the on-card logbook. */
#include "needed.h"

#include <string.h>

int needed_set_on(int on, uint32_t m) { (void)on; (void)m; return 0; }
int needed_is_on(void) { return 0; }
int needed_is_indexed(void) { return 0; }
void needed_set_awards(uint32_t m) { (void)m; }
uint32_t needed_awards_mask(void) { return 0; }
void needed_set_home(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_here(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_now(uint32_t d, uint32_t t) { (void)d; (void)t; }

void needed_flag(const char *call, const char *band, const char *mode, const char *sm,
                 int path, const struct needed_extra *ex, struct needed_result *out)
{
    (void)call; (void)band; (void)mode; (void)sm; (void)path; (void)ex;
    memset(out, 0, sizeof *out);
}

int needed_detail_text(const char *c, const char *b, const char *m, const char *s,
                       int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{
    (void)c; (void)b; (void)m; (void)s; (void)p; (void)e; (void)l;
    if (cap) o[0] = 0;
    return 0;
}

int qso_needed_line(const char *c, const char *b, const char *m, const char *s,
                    int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{
    (void)c; (void)b; (void)m; (void)s; (void)p; (void)e; (void)l;
    if (cap) o[0] = 0;
    return 0;
}

int needed_sound(int on, uint32_t f, const char *c, int tx, uint32_t t)
{
    (void)on; (void)f; (void)c; (void)tx; (void)t;
    return 0;
}

uint32_t needed_awards_load(const uint8_t *t, uint32_t n) { (void)t; (void)n; return 0; }
int needed_awards_save(uint32_t m, char *o, uint32_t cap) { (void)m; if (cap) o[0] = 0; return -1; }
const char *needed_award_key(uint32_t a) { (void)a; return 0; }
const char *needed_award_name(uint32_t a, int l) { (void)a; (void)l; return 0; }
int needed_award_checked(uint32_t a) { (void)a; return -1; }

int needed_store_load(const uint8_t *b, uint32_t n, uint32_t id) { (void)b; (void)n; (void)id; return 0; }
int needed_store_save(uint8_t *o, uint32_t cap) { (void)o; (void)cap; return -1; }
uint32_t needed_store_max_bytes(void) { return 0; }
void needed_index_begin(uint32_t id) { (void)id; }
void needed_index_add_adif(const char *a, int n) { (void)a; (void)n; }
void needed_index_done(void) {}
void needed_after_save(const char *a, int n, uint32_t id) { (void)a; (void)n; (void)id; }
