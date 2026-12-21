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
    const char *page = p->page >= 0 && p->page < N_PAGES ? pages[p->page].name : "?";

    freq_text(f, sizeof f, p->freq_hz);
    format(out, size, "%s  %s  FIL%d  > %s", f, preset_mode_name(p->mode), (int)p->filter, page);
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
