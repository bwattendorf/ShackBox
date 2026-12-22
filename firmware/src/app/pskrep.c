/* PSKReporter spots, the glue to shackbox-modes' library: see pskrep.h */
#include <string.h>
#include "ft8_view.h"
#include "pskrep.h"
#include "shackbox_pskreport.h"

int pskrep_on_of(int saved)
{
    return saved == PSKREP_SAVED_ON;
}

static int pr_letter(char c, char lo, char hi)
{
    char u = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;

    return u >= lo && u <= hi;
}

int pskrep_grid4(const char *grid, char out[5])
{
    int n = 0;

    out[0] = 0;
    if (!grid)
        return -1;
    while (grid[n] && n < 9)
        n++;
    /* a field (A-R twice), a square (two digits), then 0, 2 or 4 more */
    if ((n != 4 && n != 6 && n != 8) || !pr_letter(grid[0], 'A', 'R') || !pr_letter(grid[1], 'A', 'R') ||
        grid[2] < '0' || grid[2] > '9' || grid[3] < '0' || grid[3] > '9')
        return -1;
    for (int i = 0; i < 2; i++)
        out[i] = grid[i] >= 'a' ? (char)(grid[i] - 'a' + 'A') : grid[i];
    out[2] = grid[2];
    out[3] = grid[3];
    out[4] = 0;                         /* never the subsquare: 4 characters only */
    return 0;
}

uint32_t pskrep_slot_unix(uint32_t unix_now, uint32_t slot_s)
{
    uint32_t day;

    if (!unix_now || slot_s >= 86400u)
        return 0;
    day = unix_now - unix_now % 86400u;
    if (day + slot_s > unix_now + 60u) {        /* later than now: yesterday's */
        if (day < 86400u)
            return 0;
        day -= 86400u;
    }
    return day + slot_s;
}

uint32_t pskrep_work_bytes(void)
{
    return sbx_psk_rep_work_size(PSKREP_QUEUE, PSKREP_SEEN);
}

void pskrep_init(struct pskrep *p, uint32_t seed, void *(*take)(uint32_t n), void (*give)(void *m))
{
    memset(p, 0, sizeof *p);
    p->seed = seed;
    p->take = take;
    p->give = give;
}

/* the library's state lent and made: 0, or -1 (no memory, or refused) */
static int pr_lend(struct pskrep *p)
{
    uint32_t n = pskrep_work_bytes();
    void *m = n && p->take ? p->take(n) : 0;

    if (!m) {
        p->no_room++;
        return -1;
    }
    if (sbx_psk_rep_work_init(m, n, PSKREP_QUEUE, PSKREP_SEEN, p->seed) != 0) {
        if (p->give)
            p->give(m);
        return -1;
    }
    p->seed = p->seed * 1664525u + 1013904223u;     /* another for the next start */
    p->work = m;
    return 0;
}

/* the lent state given back (everything in it gone) */
static void pr_return(struct pskrep *p)
{
    if (!p->work)
        return;
    sbx_psk_rep_work_done(p->work);
    if (p->give)
        p->give(p->work);
    p->work = 0;
}

/* @a and @b the same text (either may be 0: "") */
static int pr_same(const char *a, const char *b)
{
    return !strcmp(a ? a : "", b ? b : "");
}

static void pr_copy(char *to, const char *from, int size)
{
    int n = 0;

    while (from && from[n] && n < size - 1) {
        to[n] = from[n];
        n++;
    }
    to[n] = 0;
}

static void pr_off(struct pskrep *p, uint32_t mono_s)
{
    if (p->active)
        sbx_psk_rep_enable_in(p->work, 0, mono_s);  /* what waited dropped, the call memory too */
    pr_return(p);
    p->active = 0;
    p->call[0] = p->grid[0] = 0;
}

int pskrep_step(struct pskrep *p, const struct pskrep_in *in, uint8_t *out, int cap)
{
    char g4[5];
    int n;

    if (!in->on || !in->call || !in->call[0] || pskrep_grid4(in->grid, g4)) {
        pr_off(p, in->mono_s);
        return 0;
    }
    if (!p->active || !pr_same(p->call, in->call) || !pr_same(p->grid, g4)) {
        pr_off(p, in->mono_s);
        if (pr_lend(p))
            return 0;                   /* no memory: asked again the next second */
        if (sbx_psk_rep_set_station_in(p->work, in->call, g4, 0, PSKREP_SOFTWARE) != 0) {
            pr_return(p);
            return 0;                   /* a call the library refuses: nothing */
        }
        pr_copy(p->call, in->call, sizeof p->call);
        memcpy(p->grid, g4, sizeof p->grid);
        sbx_psk_rep_enable_in(p->work, 1, in->mono_s);
        p->active = 1;
    }
    if (!in->wifi || !out || cap <= 0)
        return 0;                       /* spots wait (an hour at most) */
    n = sbx_psk_rep_poll_in(p->work, in->mono_s, in->unix_s, out, (uint32_t)cap);
    if (n <= 0)
        return 0;
    p->datagrams++;
    return n;
}

void pskrep_new_socket(struct pskrep *p)
{
    if (p->work)
        sbx_psk_rep_force_templates_in(p->work);
}

static int pr_add(struct pskrep *p, const char *call, const char *grid, uint32_t hz, int mode, uint32_t mono_s,
               uint32_t start)
{
    if (!p->active || !call || !call[0] || call[0] == '<' || !hz || !start)
        return 1;
    {   /* never ourselves (our own signal heard back) */
        int i = 0;

        while (call[i] && p->call[i] && (call[i] | 0x20) == (p->call[i] | 0x20))
            i++;
        if (!call[i] && !p->call[i])
            return 1;
    }
    return sbx_psk_rep_add_in(p->work, mono_s, call, grid && grid[0] ? grid : 0, hz, mode, SBX_PSK_REP_NO_SNR, start);
}

int pskrep_ft8(struct pskrep *p, const struct ft8_line *l, uint32_t mono_s, uint32_t unix_now)
{
    char call[17], grid[5];
    int mode = l->mode == FT8_M_FT4 ? SBX_PSK_REP_FT4 : l->mode == FT8_M_JT65 ? SBX_PSK_REP_JT65
               : SBX_PSK_REP_FT8;

    if (!p->active || ft8_sender(l->text, call, sizeof call))
        return 1;
    if (ft8_msg_grid(l->text, grid))
        grid[0] = 0;
    return pr_add(p, call, grid, l->dial_hz ? l->dial_hz + l->hz : 0, mode, mono_s,
               pskrep_slot_unix(unix_now, l->slot_s));
}

int pskrep_wspr(struct pskrep *p, const struct wspr_spot *s, uint32_t mono_s, uint32_t unix_now)
{
    if (!p->active || s->freq_dhz < 0)
        return 1;
    return pr_add(p, s->call, s->grid, s->dial_hz ? s->dial_hz + (uint32_t)wspr_spot_hz(s) : 0, SBX_PSK_REP_WSPR,
               mono_s, pskrep_slot_unix(unix_now, s->slot_s));
}
