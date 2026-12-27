/* A stand-in for shackbox-modes' one-tap presets (shackbox_presets.h), for
 * the simulator, which links no Rust library. Not the library: it reads
 * the file's five fields and wpm, pitch, ft8off and path, refuses any
 * other key as unknown, and keeps the library's shipped defaults; the
 * library's own rules are tested in shackbox-modes (crates/presets) and
 * through its PC build by tests/test_preset.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "shackbox_presets.h"
#include "shackbox_rptdir.h"

#define TAG 0x31525046u                 /* "FPR1" */
#define FPR_HEADER "# ShackBox presets v1: name;frequency;mode;filter;page[;key=value]... (docs/PRESETS.md)"

static const char *const mode_names[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM", "DV", "DMR",
                                          "YSF", "P25", "M17", "NXDN48", "NXDN96" };
static const char *const page_names[] = { "MAIN", "FT8", "FT4", "WSPR", "KEYER", "RTTY", "PSK", "APRS",
                                          "WINLINK", "POTA", "SSTV", "RPTDIR", "SAT", "SCANNER", "CLOCK", "DV" };

/* one list (the page has one open at a time); the caller's memory only
 * carries a tag, so a work not made (or done) is refused as the library
 * refuses it */
static struct sbx_preset list[SBX_PRESET_MAX];
static int n, lines, errors, bad_line[8], bad_code[8];

static int ok(void *work)
{
    uint32_t t;

    if (!work)
        return 0;
    memcpy(&t, work, 4);
    return t == TAG;
}

uint32_t sbx_preset_work_size(void)
{
    return 8;
}

int sbx_preset_work_init(void *mem, uint32_t len)
{
    uint32_t t = TAG;

    if (!mem)
        return -1;
    if (len < sbx_preset_work_size())
        return -2;
    memcpy(mem, &t, 4);
    n = lines = errors = 0;
    return 0;
}

void sbx_preset_work_done(void *work)
{
    if (ok(work))
        memset(work, 0, 4);
}

void sbx_preset_clear_in(void *work)
{
    if (ok(work))
        n = lines = errors = 0;
}

static void put(const char *name, uint32_t hz, int mode, int filter, int page, int wpm, int pitch, int off,
                const char *path)
{
    struct sbx_preset *p = &list[n++];

    memset(p, 0, sizeof *p);
    strncpy(p->name, name, sizeof p->name - 1);
    strncpy(p->aprs_path, path, sizeof p->aprs_path - 1);
    p->freq_hz = hz, p->mode = mode, p->filter = filter, p->page = page;
    p->cw_wpm = wpm, p->cw_pitch_hz = pitch, p->ft8_offset_hz = off;
}

int sbx_preset_defaults_in(void *work)
{
    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    sbx_preset_clear_in(work);
    put("POTA 20m CW", 14062000, SBX_PRESET_MODE_CW, 2, SBX_PRESET_PAGE_POTA, 20, 600, -1, "");
    put("FT8 40m", 7074000, SBX_PRESET_MODE_USB, 1, SBX_PRESET_PAGE_FT8, -1, -1, 1500, "");
    put("FT8 20m", 14074000, SBX_PRESET_MODE_USB, 1, SBX_PRESET_PAGE_FT8, -1, -1, 1500, "");
    put("2m APRS", 144390000, SBX_PRESET_MODE_FM, 1, SBX_PRESET_PAGE_APRS, -1, -1, -1, "WIDE1-1,WIDE2-1");
    put("Winlink 2m packet", 145010000, SBX_PRESET_MODE_FM, 1, SBX_PRESET_PAGE_WINLINK, -1, -1, -1, "");
    return n;
}

static int word(const char *s, int len, const char *const *names, int count)
{
    for (int i = 0; i < count; i++)
        if ((int)strlen(names[i]) == len && !strncasecmp(s, names[i], (size_t)len))
            return i;
    return -1;
}

static int refuse(int line, int code)
{
    if (errors < 8)
        bad_line[errors] = line, bad_code[errors] = code;
    errors++;
    return -code;
}

int sbx_preset_line_in(void *work, const char *text, int len)
{
    char s[201];
    int line = lines + 1;

    static const char *const modes[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM", "DV", "DMR",
                                         "YSF", "P25", "M17", "NXDN48", "NXDN96" };
    static const char *const pages[] = { "MAIN", "FT8", "FT4", "WSPR", "KEYER", "RTTY", "PSK", "APRS",
                                         "WINLINK", "POTA", "SSTV", "RPTDIR", "SAT", "SCANNER", "CLOCK", "DV" };
    const char *f[12];
    int fl[12], k = 0, mode, page, wpm = -1, pitch = -1, off = -1;
    int dup = 0, tone = 0, dcs = 0;
    char name[25] = "", path[41] = "";
    uint32_t hz = 0, scale = 0;

    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    lines++;
    if (len > 200)
        return refuse(line, SBX_PRESET_E_TOO_LONG);
    memcpy(s, text, (size_t)len);
    s[len] = 0;
    const char *t = s;

    while (*t == ' ')
        t++;
    if (!*t || *t == '#' || *t == '\r')
        return 0;
    for (const char *p = t; k < 12;) {
        const char *e = strchr(p, ';');

        f[k] = p;
        fl[k] = e ? (int)(e - p) : (int)strcspn(p, "\r");
        k++;
        if (!e)
            break;
        p = e + 1;
    }
    if (k < 5)
        return refuse(line, SBX_PRESET_E_FIELDS);
    if (fl[0] < 1 || fl[0] > 24)
        return refuse(line, SBX_PRESET_E_NAME);
    memcpy(name, f[0], (size_t)fl[0]);
    for (int i = 0; i < fl[1]; i++) {
        char c = f[1][i];

        if (c == '.' && !scale)
            scale = 1000000;
        else if (c >= '0' && c <= '9') {
            hz = hz * 10 + (uint32_t)(c - '0');
            if (scale > 1)
                scale /= 10;
        } else
            return refuse(line, SBX_PRESET_E_FREQ);
    }
    hz *= scale ? scale : 1;
    if (!hz)
        return refuse(line, SBX_PRESET_E_FREQ);
    if ((mode = word(f[2], fl[2], modes, 15)) < 0)
        return refuse(line, SBX_PRESET_E_MODE);
    if (fl[3] != 1 || f[3][0] < '1' || f[3][0] > '3')
        return refuse(line, SBX_PRESET_E_FILTER);
    if ((page = word(f[4], fl[4], pages, 16)) < 0)
        return refuse(line, SBX_PRESET_E_PAGE);
    for (int i = 5; i < k; i++) {
        const char *eq = memchr(f[i], '=', (size_t)fl[i]);
        int kl = eq ? (int)(eq - f[i]) : 0, v = eq ? atoi(eq + 1) : 0;

        if (!eq)
            return refuse(line, SBX_PRESET_E_SETTING);
        if (kl == 3 && !strncmp(f[i], "wpm", 3))
            wpm = v;
        else if (kl == 5 && !strncmp(f[i], "pitch", 5))
            pitch = v;
        else if (kl == 6 && !strncmp(f[i], "ft8off", 6))
            off = v;
        else if (kl == 4 && !strncmp(f[i], "path", 4))
            memcpy(path, eq + 1, (size_t)(fl[i] - 5 < 40 ? fl[i] - 5 : 40));
        else if (kl == 6 && !strncmp(f[i], "duplex", 6))
            dup = atoi(eq + 1);
        else if (kl == 4 && !strncmp(f[i], "tone", 4)) {
            const char *dot = memchr(eq + 1, '.', (size_t)(fl[i] - 5));

            tone = atoi(eq + 1) * 10 + (dot && dot[1] >= '0' && dot[1] <= '9' ? dot[1] - '0' : 0);
        } else if (kl == 3 && !strncmp(f[i], "dcs", 3))
            dcs = atoi(eq + 1);
        else
            return refuse(line, SBX_PRESET_E_UNKNOWN_KEY);
    }
    if (n >= SBX_PRESET_MAX)
        return refuse(line, SBX_PRESET_E_FULL);
    put(name, hz, mode, f[3][0] - '0', page, wpm, pitch, off, path);
    list[n - 1].duplex_hz = dup, list[n - 1].tone_dhz = tone, list[n - 1].dcs = dcs;
    return 1;
}

int sbx_preset_count_in(void *work)
{
    return ok(work) ? n : SBX_PRESET_BAD_WORK;
}

void sbx_preset_stats_in(void *work, int *l, int *e)
{
    *l = ok(work) ? lines : 0, *e = ok(work) ? errors : 0;
}

int sbx_preset_report_in(void *work, int k, int *line, int *code)
{
    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (k < 0 || k >= errors || k >= 8)
        return -1;
    *line = bad_line[k], *code = bad_code[k];
    return 0;
}

int sbx_preset_get_in(void *work, int i, struct sbx_preset *out)
{
    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (i < 0 || i >= n)
        return -1;
    *out = list[i];
    return 0;
}

int sbx_preset_check_in(void *work, int i, const uint32_t *limits, int pairs)
{
    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (i < 0 || i >= n || !limits)
        return SBX_PRESET_BAD_ARG;
    if (pairs <= 0)
        return -SBX_PRESET_R_NO_LIMITS;
    for (int k = 0; k < pairs; k++)
        if (list[i].freq_hz >= limits[2 * k] && list[i].freq_hz <= limits[2 * k + 1])
            return 0;
    return -SBX_PRESET_R_OUT_OF_BAND;
}

/* the editor: the same checks as the file's rules, close enough for the
 * simulator (the library's own round-trip is tested by cargo and the
 * real-library host test) */
static int dup_name(const char *name, int skip)
{
    for (int i = 0; i < n; i++)
        if (i != skip && !strcasecmp(list[i].name, name))
            return 1;
    return 0;
}

int sbx_preset_set_in(void *work, int i, const struct sbx_preset *p)
{
    struct sbx_preset q;
    int len;

    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (!p || i < 0 || i > n)
        return -SBX_PRESET_E_FIELDS;
    q = *p;
    q.name[sizeof q.name - 1] = 0;
    q.aprs_path[sizeof q.aprs_path - 1] = 0;
    len = (int)strlen(q.name);
    if (len < 1 || len > 24)
        return -SBX_PRESET_E_NAME;
    if (!q.freq_hz)
        return -SBX_PRESET_E_FREQ;
    if (q.filter < 1 || q.filter > 3)
        return -SBX_PRESET_E_FILTER;
    /* a mode or page the line format cannot name, or a bad tone/DCS,
     * cannot be written and read back: the library calls it a bad value */
    if (q.mode < 0 || q.mode > SBX_PRESET_MODE_NXDN96 || q.page < 0 || q.page > SBX_PRESET_PAGE_DV)
        return -SBX_PRESET_E_VALUE;
    if (q.tone_dhz < 0 || q.dcs < 0 || q.dcs > 999)
        return -SBX_PRESET_E_VALUE;
    if (dup_name(q.name, i == n ? -1 : i))
        return -SBX_PRESET_E_DUPLICATE;
    if (i == n && n >= SBX_PRESET_MAX)
        return -SBX_PRESET_E_FULL;
    list[i] = q;
    if (i == n)
        n++;
    return 0;
}

int sbx_preset_remove_in(void *work, int i)
{
    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (i < 0 || i >= n)
        return -1;
    for (int k = i; k < n - 1; k++)
        list[k] = list[k + 1];
    n--;
    return 0;
}

int sbx_preset_write_in(void *work, int i, char *out, int cap)
{
    struct sbx_preset *p;
    char line[256];
    int m;

    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    if (i < 0 || i >= n)
        return -1;
    p = &list[i];
    m = snprintf(line, sizeof line, "%s;%lu;%s;%d;%s", p->name, (unsigned long)p->freq_hz,
                 mode_names[p->mode], (int)p->filter, page_names[p->page]);
    if (p->ft8_offset_hz >= 0)
        m += snprintf(line + m, sizeof line - m, ";ft8off=%d", (int)p->ft8_offset_hz);
    if (p->cw_wpm >= 0)
        m += snprintf(line + m, sizeof line - m, ";wpm=%d", (int)p->cw_wpm);
    if (p->cw_pitch_hz >= 0)
        m += snprintf(line + m, sizeof line - m, ";pitch=%d", (int)p->cw_pitch_hz);
    if (p->aprs_path[0])
        m += snprintf(line + m, sizeof line - m, ";path=%s", p->aprs_path);
    if (p->duplex_hz)
        m += snprintf(line + m, sizeof line - m, ";duplex=%d", (int)p->duplex_hz);
    if (p->tone_dhz > 0)
        m += snprintf(line + m, sizeof line - m, ";tone=%d.%d", (int)(p->tone_dhz / 10), (int)(p->tone_dhz % 10));
    if (p->dcs)
        m += snprintf(line + m, sizeof line - m, ";dcs=%03d", (int)p->dcs);
    if (m < 0 || m >= cap)
        return -1;
    memcpy(out, line, (size_t)m);
    out[m] = 0;
    return m;
}

int sbx_preset_header(char *out, int cap)
{
    int m = (int)strlen(FPR_HEADER);

    if (!out || cap <= m)
        return -1;
    memcpy(out, FPR_HEADER, (size_t)m);
    out[m] = 0;
    return m;
}

static int rpt_mode(int m)
{
    switch (m) {
    case SBX_RPT_FM:
    case SBX_RPT_NFM:
        return SBX_PRESET_MODE_FM;
    case SBX_RPT_DV:
        return SBX_PRESET_MODE_DV;
    case SBX_RPT_DMR:
        return SBX_PRESET_MODE_DMR;
    case SBX_RPT_YSF:
        return SBX_PRESET_MODE_YSF;
    case SBX_RPT_P25:
        return SBX_PRESET_MODE_P25;
    case SBX_RPT_NXDN:
        return SBX_PRESET_MODE_NXDN48;
    case SBX_RPT_M17:
        return SBX_PRESET_MODE_M17;
    default:
        return -1;
    }
}

int sbx_preset_add_nearest_in(void *work, int max)
{
    int added = 0, cnt = sbx_rptdir_count();

    if (!ok(work))
        return SBX_PRESET_BAD_WORK;
    for (int i = 0; i < cnt && added < max; i++) {
        struct sbx_rpt r;
        struct sbx_preset p;
        int mode, d;

        if (sbx_rptdir_get(i, &r) || !r.call[0] || (mode = rpt_mode(r.mode)) < 0)
            continue;
        memset(&p, 0, sizeof p);
        snprintf(p.name, sizeof p.name, "%s %lu.%03lu", r.call, (unsigned long)(r.out_khz / 1000),
                 (unsigned long)(r.out_khz % 1000));
        p.freq_hz = r.out_khz * 1000;
        p.mode = mode;
        p.filter = 1;
        p.page = mode == SBX_PRESET_MODE_FM ? SBX_PRESET_PAGE_MAIN : SBX_PRESET_PAGE_DV;
        p.ft8_offset_hz = p.cw_wpm = p.cw_pitch_hz = -1;
        p.duplex_hz = r.offset_khz * 1000;
        p.tone_dhz = r.tone_dhz >= 600 && r.tone_dhz <= 2600 ? r.tone_dhz : 0;
        d = r.dcs;
        p.dcs = d > 0 && d <= 777 && d / 100 < 8 && d / 10 % 10 < 8 && d % 10 < 8 ? d : 0;
        if (sbx_preset_set_in(work, n, &p) == 0)
            added++;
    }
    return added;
}
