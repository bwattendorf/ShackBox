/* One-tap presets: see preset.h. Tuning only. */
#include "FreeRTOS.h"
#include "lang.h"
#include "lib.h"
#include "page_mem.h"
#include "preset.h"

_Static_assert(SBX_PRESET_MODE_LSB == 0 && SBX_PRESET_MODE_NXDN96 == 14,
               "the library's mode codes are the radio's RADIO_* (drivers/radio.h)");

/* what the IC-705 receives: 30 kHz .. 200 MHz and 400 .. 470 MHz; the
 * radio's own rule (radio_can_tune, radio_mode_ok) is asked as well */
const uint32_t preset_rx_limits[PRESET_RX_LIMITS * 2] = {
    30000u, 199999999u,
    400000000u, 470000000u,
};

static const char *const modes[] = {
    "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM", "DV", "DMR", "YSF", "P25", "M17", "NXDN48", "NXDN96",
};
#define N_MODES (int)(sizeof modes / sizeof modes[0])

const char *preset_mode_name(int mode)
{
    return mode >= 0 && mode < N_MODES ? modes[mode] : "?";
}

/* each SBX_PRESET_PAGE_*: its name on the row, and the page it opens */
static const struct {
    const char *name;
    enum page page;
} pages[] = {
    [SBX_PRESET_PAGE_MAIN] = { "MAIN", P_NONE },
    [SBX_PRESET_PAGE_FT8] = { "FT8", P_FT8 },
    [SBX_PRESET_PAGE_FT4] = { "FT4", P_FT8 },           /* FT8's page: FT4 on its mode key */
    [SBX_PRESET_PAGE_WSPR] = { "WSPR", P_WSPR },
    [SBX_PRESET_PAGE_KEYER] = { "KEYER", P_KEYER },
    [SBX_PRESET_PAGE_RTTY] = { "RTTY", P_RTTY },
    [SBX_PRESET_PAGE_PSK] = { "PSK", P_PSK },
    [SBX_PRESET_PAGE_APRS] = { "APRS", P_APRS },
    [SBX_PRESET_PAGE_WINLINK] = { "WINLINK", P_WINLINK },
    [SBX_PRESET_PAGE_POTA] = { "POTA", P_POTA },
    [SBX_PRESET_PAGE_SSTV] = { "SSTV", P_SSTV },
    [SBX_PRESET_PAGE_RPTDIR] = { "RPT DIR", P_RPTDIR },
    [SBX_PRESET_PAGE_SAT] = { "SAT", P_SAT },
    [SBX_PRESET_PAGE_SCANNER] = { "SCAN", P_SCAN },     /* SCAN; its SCANNER key from there */
    [SBX_PRESET_PAGE_CLOCK] = { "CLOCK", P_WORLD },
    [SBX_PRESET_PAGE_DV] = { "DV", P_NONE },            /* the radio's screen, in the DV mode */
};
#define N_PAGES (int)(sizeof pages / sizeof pages[0])

const char *preset_page_name(int page)
{
    return page >= 0 && page < N_PAGES ? pages[page].name : "?";
}

enum page preset_page(const struct sbx_preset *p, int *digi)
{
    enum page to = p && p->page >= 0 && p->page < N_PAGES ? pages[p->page].page : P_NONE;
    int g = menu_nav_digi_page(to);

    *digi = g < 0 ? 0 : g;
    return to;
}

void *preset_open(void)
{
    uint32_t n = sbx_preset_work_size();
    void *m = page_mem_take(n, "preset list");

    if (m && sbx_preset_work_init(m, n)) {
        vPortFree(m);
        m = 0;
    }
    return m;
}

void preset_close(void *work)
{
    if (!work)
        return;
    sbx_preset_work_done(work);
    vPortFree(work);
}

int preset_tune(void *work, int i, const struct preset_radio *r)
{
    struct sbx_preset p;
    int f;

    if (sbx_preset_get_in(work, i, &p))
        return PRESET_NO_SUCH;
    if (sbx_preset_check_in(work, i, preset_rx_limits, PRESET_RX_LIMITS))
        return PRESET_OUT_OF_RANGE;
    if (!r->can_tune(p.freq_hz) || !r->mode_ok(p.mode, p.freq_hz))
        return PRESET_CANNOT_TUNE;
    r->request(p.freq_hz, p.mode);
    f = p.filter - 1;                   /* FIL1 the widest */
    if (f >= 0 && f < r->filter_count(p.mode))
        r->filter(f);
    return PRESET_TUNED;
}

void preset_load(void *work, const char *s, int n)
{
    sbx_preset_clear_in(work);
    for (int i = 0, start = 0; i <= n; i++)
        if (i == n || s[i] == '\n') {
            if (i > start || i < n)     /* a last line with no newline; not the nothing after one */
                sbx_preset_line_in(work, s + start, i - start); /* the library numbers the lines */
            start = i + 1;
        }
}

/* @hz as the radio's screen shows it: 14.062.00 (MHz, kHz, tens of Hz) */
static void freq_text(char *out, int size, uint32_t hz)
{
    format(out, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz / 1000u % 1000u),
           (unsigned long)(hz % 1000u / 10u));
}

void preset_row(const struct sbx_preset *p, char *out, int size)
{
    char f[16];

    freq_text(f, sizeof f, p->freq_hz);
    format(out, size, "%s  %s  FIL%d  > %s", f, preset_mode_name(p->mode), (int)p->filter,
           preset_page_name(p->page));
}

/* @s appended to @out (@n its length so far), ", " between */
static int add(char *out, int size, int n, const char *s)
{
    if (n && n < size - 2)
        n += format(out + n, size - n, ", ");
    if (n < size - 1)
        n += format(out + n, size - n, "%s", s);
    return n;
}

void preset_extras(const struct sbx_preset *p, char *out, int size)
{
    char t[64];
    int n = 0;

    out[0] = 0;
    if (p->ft8_offset_hz >= 0) {
        format(t, sizeof t, tr(STR_PRESET_X_FT8_OFFSET), (int)p->ft8_offset_hz);
        n = add(out, size, n, t);
    }
    if (p->cw_wpm >= 0) {
        format(t, sizeof t, tr(STR_PRESET_X_WPM), (int)p->cw_wpm);
        n = add(out, size, n, t);
    }
    if (p->cw_pitch_hz >= 0) {
        format(t, sizeof t, tr(STR_PRESET_X_PITCH), (int)p->cw_pitch_hz);
        n = add(out, size, n, t);
    }
    if (p->aprs_path[0]) {
        format(t, sizeof t, tr(STR_PRESET_X_PATH), p->aprs_path);
        n = add(out, size, n, t);
    }
    if (p->duplex_hz) {
        int32_t k = p->duplex_hz / 1000;

        format(t, sizeof t, tr(STR_PRESET_X_SHIFT), k < 0 ? "-" : "+", (int)(k < 0 ? -k : k));
        n = add(out, size, n, t);
    }
    if (p->tone_dhz) {
        format(t, sizeof t, tr(STR_PRESET_X_TONE), (int)(p->tone_dhz / 10), (int)(p->tone_dhz % 10));
        n = add(out, size, n, t);
    }
    if (p->dcs) {
        format(t, sizeof t, tr(STR_PRESET_X_DCS), (int)p->dcs);
        add(out, size, n, t);
    }
}

const char *preset_error_text(int code)
{
    static const uint16_t why[] = {
        [SBX_PRESET_E_TOO_LONG] = STR_PRESET_E_TOO_LONG, [SBX_PRESET_E_FIELDS] = STR_PRESET_E_FIELDS,
        [SBX_PRESET_E_NAME] = STR_PRESET_E_NAME, [SBX_PRESET_E_FREQ] = STR_PRESET_E_FREQ,
        [SBX_PRESET_E_MODE] = STR_PRESET_E_MODE, [SBX_PRESET_E_FILTER] = STR_PRESET_E_FILTER,
        [SBX_PRESET_E_PAGE] = STR_PRESET_E_PAGE, [SBX_PRESET_E_SETTING] = STR_PRESET_E_SETTING,
        [SBX_PRESET_E_UNKNOWN_KEY] = STR_PRESET_E_UNKNOWN_KEY, [SBX_PRESET_E_VALUE] = STR_PRESET_E_VALUE,
        [SBX_PRESET_E_REPEATED] = STR_PRESET_E_REPEATED, [SBX_PRESET_E_DUPLICATE] = STR_PRESET_E_DUPLICATE,
        [SBX_PRESET_E_FULL] = STR_PRESET_E_FULL,
    };

    return code > 0 && code < (int)(sizeof why / sizeof why[0]) ? tr_id(why[code]) : "?";
}

/* ---- the editor: see preset.h. Pure; nothing here reaches the radio. */

int preset_file_text(void *work, char *out, int cap)
{
    int n = sbx_preset_header(out, cap), c = sbx_preset_count_in(work), r;

    if (n < 0 || c < 0)
        return -1;
    for (int i = 0; i < c; i++) {
        if (n + 1 >= cap)
            return -1;
        out[n++] = '\n';
        r = sbx_preset_write_in(work, i, out + n, cap - n);
        if (r < 0)
            return -1;
        n += r;                         /* its NUL at out[n], overwritten next */
    }
    if (n + 1 >= cap)
        return -1;
    out[n++] = '\n';
    out[n] = 0;
    return n;
}

static int wrap(int v, int lo, int hi, int dir)
{
    if (v < lo || v > hi)
        return lo;
    v += dir < 0 ? -1 : 1;
    if (v > hi)
        v = lo;
    if (v < lo)
        v = hi;
    return v;
}

int preset_mode_step(int mode, int dir)
{
    return wrap(mode, SBX_PRESET_MODE_LSB, SBX_PRESET_MODE_NXDN96, dir);
}

int preset_page_step(int page, int dir)
{
    return wrap(page, SBX_PRESET_PAGE_MAIN, SBX_PRESET_PAGE_DV, dir);
}

int preset_filter_step(int filter, int dir)
{
    return wrap(filter, 1, 3, dir);
}

/* repeater shifts: none first, then the standard pairs */
static const int32_t shifts[] = {
    0, -600000, 600000, -1600000, 1600000, -5000000, 5000000,
};
#define N_SHIFTS (int)(sizeof shifts / sizeof shifts[0])

int preset_shift_count(void)
{
    return N_SHIFTS;
}

int32_t preset_shift_hz(int i)
{
    return i >= 0 && i < N_SHIFTS ? shifts[i] : 0;
}

void preset_shift_text(int32_t hz, char *out, int size)
{
    const char *sign = hz < 0 ? "-" : "+";
    int32_t a = hz < 0 ? -hz : hz;

    if (!hz)
        format(out, size, "%s", tr(STR_PRESET_NONE));
    else if (a % 1000000 == 0)
        format(out, size, "%s%d.000 MHz", sign, (int)(a / 1000000));
    else
        format(out, size, "%s%d kHz", sign, (int)(a / 1000));
}

int preset_shift_index(int32_t hz)
{
    for (int i = 0; i < N_SHIFTS; i++)
        if (shifts[i] == hz)
            return i;
    return 0;
}

/* the 50 standard CTCSS tones in 0.1 Hz, none first */
static const int16_t tones[] = {
    0, 670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148,
    1188, 1230, 1273, 1318, 1365, 1413, 1462, 1500, 1514, 1567, 1598, 1622, 1655, 1679, 1713,
    1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291,
    2336, 2418, 2503, 2541,
};
#define N_TONES (int)(sizeof tones / sizeof tones[0])

int preset_tone_count(void)
{
    return N_TONES;
}

int32_t preset_tone_dhz(int i)
{
    return i >= 0 && i < N_TONES ? tones[i] : 0;
}

void preset_tone_text(int32_t dhz, char *out, int size)
{
    if (dhz <= 0)
        format(out, size, "%s", tr(STR_PRESET_NONE));
    else
        format(out, size, "%d.%d Hz", (int)(dhz / 10), (int)(dhz % 10));
}

int preset_tone_index(int32_t dhz)
{
    for (int i = 0; i < N_TONES; i++)
        if (tones[i] == dhz)
            return i;
    return 0;
}

/* common APRS digipeat paths, none first */
static const char *const paths[] = {
    "", "WIDE1-1", "WIDE1-1,WIDE2-1", "WIDE2-1", "WIDE2-2",
};
#define N_PATHS (int)(sizeof paths / sizeof paths[0])

int preset_path_count(void)
{
    return N_PATHS;
}

const char *preset_path_at(int i)
{
    return i >= 0 && i < N_PATHS ? paths[i] : "";
}

int preset_path_index(const char *path)
{
    for (int i = 0; i < N_PATHS; i++)
        if (!strcmp(paths[i], path))
            return i;
    return 0;
}
