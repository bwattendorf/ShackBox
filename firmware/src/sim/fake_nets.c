/* A stand-in for shackbox-modes' net finder (shackbox_netfinder.h), for
 * the screen simulator (sim.mk takes every .c file in sim/). It is NOT the
 * library: the radio's build links the real crate (crates/netfinder,
 * tested there). Here a small made-up list lets the NETS page draw its
 * views for the screenshots and tools/test_sim_apps.py. Made-up nets,
 * calls and frequencies only (K1ABC/N0CALL); nothing tunes or transmits. */
#include <stdint.h>
#include "lib.h"
#include "shackbox_netfinder.h"

static struct sbx_net cann[5];
static int built;

/* a bounded copy, returning the bytes written */
static int cp(char *d, const char *s, uint32_t cap)
{
    uint32_t n = strlen(s);

    if (cap == 0)
        return 0;
    if (n > cap - 1)
        n = cap - 1;
    memcpy(d, s, n);
    d[n] = 0;
    return (int)n;
}

static void set(struct sbx_net *n, const char *name, uint32_t hz, int mode, int repeat,
                int days, int weekday, int start_min, int dur, int tz_kind, int tz_value,
                int follow, int remind, const char *ncs, const char *notes)
{
    memset(n, 0, sizeof *n);
    cp(n->name, name, sizeof n->name);
    n->freq_hz = hz;
    n->mode = mode;
    n->repeat = repeat;
    n->days = days;
    n->weekday = weekday;
    n->start_min = start_min;
    n->dur_min = dur;
    n->tz_kind = tz_kind;
    n->tz_value = tz_value;
    n->follow = follow;
    n->remind_min = remind;
    cp(n->net_control, ncs, sizeof n->net_control);
    cp(n->notes, notes, sizeof n->notes);
}

static void build(void)
{
    if (built)
        return;
    built = 1;
    set(&cann[0], "Example RV Travelers Net", 14266500, SBX_NET_MODE_USB, SBX_NET_REPEAT_DAILY, 0, 0,
        18 * 60, 60, SBX_NET_TZ_UTC, 0, 1, 10, "N0CALL", "Made-up");
    set(&cann[1], "Sample County ARES", 146940000, SBX_NET_MODE_FM, SBX_NET_REPEAT_WEEKLY, 1 << 1, 0,
        20 * 60, 45, SBX_NET_TZ_NAMED, 1, 0, 0, "K1ABC", "say hi");
    cann[1].offset_hz = -600000;
    cann[1].tone_dhz = 1000;
    set(&cann[2], "Pretend DMR Net", 446075000, SBX_NET_MODE_DMR, SBX_NET_REPEAT_MONTHLY, 0b1010, 2,
        20 * 60, 60, SBX_NET_TZ_RADIO, 0, 1, 15, "", "TG 31");
    set(&cann[3], "Made-up 40m Net", 7263500, SBX_NET_MODE_LSB, SBX_NET_REPEAT_WEEKLY, (1 << 0) | (1 << 6), 0,
        2 * 60, 90, SBX_NET_TZ_UTC, 0, 0, 0, "N0CALL", "weekend");
    set(&cann[4], "Fake 2m Simplex", 146520000, SBX_NET_MODE_FM, SBX_NET_REPEAT_DAILY, 0, 0,
        60, 30, SBX_NET_TZ_RADIO, 0, 0, 0, "", "");
}

uint32_t sbx_net_work_size(void)
{
    return 64;
}

int sbx_net_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < sbx_net_work_size())
        return -2;
    build();
    return 0;
}

void sbx_net_work_done(void *w)
{
    (void)w;
}

void sbx_net_clear(void *w)
{
    (void)w;
}

int sbx_net_set_radio_zone(void *w, int32_t std_min, int32_t rule)
{
    (void)w, (void)std_min, (void)rule;
    return 0;
}

void sbx_net_import_begin(void *w)
{
    (void)w;
}

int sbx_net_import_feed(void *w, const uint8_t *data, uint32_t n)
{
    (void)w, (void)data, (void)n;
    return 0;
}

int sbx_net_import_end(void *w)
{
    (void)w;
    return 0;
}

void sbx_net_import_stats(void *w, uint32_t *added, uint32_t *folded, uint32_t *errors)
{
    (void)w;
    if (added)
        *added = 5;
    if (folded)
        *folded = 0;
    if (errors)
        *errors = 0;
}

int sbx_net_import_error(void *w, uint32_t i, uint32_t *line, int32_t *reason)
{
    (void)w, (void)i, (void)line, (void)reason;
    return -1;
}

int sbx_net_count(void *w)
{
    (void)w;
    build();
    return 5;
}

int sbx_net_get(void *w, uint32_t i, struct sbx_net *out)
{
    (void)w;
    build();
    if (i >= 5 || !out)
        return -1;
    *out = cann[i];
    return 0;
}

int sbx_net_put(void *w, uint32_t i, const struct sbx_net *net)
{
    (void)w, (void)i, (void)net;
    return -1;
}

int sbx_net_remove(void *w, uint32_t i)
{
    (void)w, (void)i;
    return -1;
}

int sbx_net_export_header(char *out, uint32_t cap)
{
    return (int)cp(out, "Name,Frequency,Mode,Days,Time\r\n", cap);
}

int sbx_net_export_row(void *w, uint32_t i, char *out, uint32_t cap)
{
    (void)w;
    if (i >= 5)
        return -1;
    return (int)cp(out, cann[i].name, cap);
}

int sbx_net_next_start(void *w, uint32_t i, int64_t after, int64_t *start)
{
    (void)w;
    if (i >= 5 || !start)
        return -1;
    *start = after + 1800 * ((int64_t)i + 1);
    return 0;
}

int sbx_net_on_now(void *w, int64_t now, int32_t *idx, int64_t *starts, uint32_t max)
{
    (void)w;
    build();
    if (max >= 1 && idx && starts) {
        idx[0] = 0;
        starts[0] = now - 600;          /* net 0 started 10 min ago */
    }
    return 1;
}

int sbx_net_upcoming(void *w, int64_t from, int followed_only, int32_t *idx, int64_t *starts,
                     uint32_t max)
{
    static const int order[4] = { 4, 1, 2, 3 };
    int k = 0;

    (void)w;
    build();
    for (int j = 0; j < 4 && (uint32_t)k < max; j++) {
        int n = order[j];

        if (followed_only && !cann[n].follow)
            continue;
        if (idx)
            idx[k] = n;
        if (starts)
            starts[k] = from + 1800 * ((int64_t)k + 1);
        k++;
    }
    return k;
}

int sbx_net_events(void *w, int64_t prev, int64_t now, struct sbx_net_event *out, uint32_t max)
{
    (void)w, (void)prev, (void)now, (void)out, (void)max;
    return 0;
}

int sbx_net_next_event(void *w, int64_t after, int64_t *at)
{
    (void)w, (void)after, (void)at;
    return -1;
}

int sbx_net_zone_count(void)
{
    return 2;
}

int sbx_net_zone_find(const char *name)
{
    (void)name;
    return 1;
}

int sbx_net_zone_name(int id, char *out, uint32_t cap)
{
    if (id == 1) {
        cp(out, "America/New_York", cap);
        return 0;
    }
    if (id == 2) {
        cp(out, "Europe/London", cap);
        return 0;
    }
    return -1;
}
