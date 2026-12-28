/* The colour themes: see theme_set.h and docs/THEMES.md */
#include "theme_set.h"

/* ------------------------------------------------------------ the themes */

#define TILES(t0, t1, t2, t3, t4)  t0, t1, t2, t3, t4
/* the tile style every built-in theme has: Classic's shapes */
#define CLASSIC_STYLE  UI_TILE_RADIUS_CLASSIC, UI_SHAPE_RAISED, UI_LIST_LINES

/* Classic: the radio's look before themes, colour for colour (theme.h's
 * values, the tiles' table in theme.c, the pages' picked-row blue
 * 0x0E6A80, popup.c's card, meter.c's bars, scope.c's sweep) */
const struct ui_theme ui_themes[UI_THEMES_BUILT_IN] = {
    [UI_THEME_CLASSIC] = { {
        0x06090E, 0x101620, 0x111721, 0x1B2230, 0x161E2A, 0x222C3C, 0x2C3A4C, 0x1E2632,
        0xECF0F5, 0x788494, 0x404A5A, 0x40CEEC, 0xFFB840, 0x60DC8C, 0xF45048, 0x9678FF,
        0x0E6A80, 0x1C2533, 0x34445C, 0x121824, 0x1E2838,
        TILES(0x4A566C, 0x161C26, 0x7C8AA2, 0x020408, 0x5C6A84),
        TILES(0x4CA8F0, 0x144C9C, 0xA8D8FF, 0x04183C, 0x70BCF8),
        TILES(0xC88A28, 0x5C3C08, 0xFFD890, 0x2C1C04, 0xDCA040),
        TILES(0x262E3A, 0x12161E, 0x343C4A, 0x020408, 0x262E3A),
        0x3C78DC, 0x283240,
        0x000000, 0x4A5058, 0x404040, 0xCDCDDE, 0xF4F4FF, 0xFF7028,
    }, UI_WF_BLUE, CLASSIC_STYLE },
    /* Night: dim reds and ambers on black for eyes used to the dark; no
     * blue or white light. Transmit stays the one pure, bright red. */
    [UI_THEME_NIGHT] = { {
        0x000000, 0x070101, 0x090202, 0x120404, 0x0E0303, 0x180505, 0x3A1008, 0x220806,
        0xC87838, 0x8A4A24, 0x4A2410, 0xE08848, 0xFFA040, 0xB08830, 0xFF1010, 0xA05060,
        0x4A1408, 0x180505, 0x3C1408, 0x0A0202, 0x160404,
        TILES(0x3A1610, 0x140604, 0x5A2418, 0x000000, 0x4C1C14),
        TILES(0x7A2C10, 0x381004, 0xB05030, 0x140400, 0x8E3618),
        TILES(0x8C5410, 0x3C2004, 0xD08840, 0x140C00, 0xA06420),
        TILES(0x1C0A08, 0x0C0404, 0x2A100C, 0x000000, 0x1C0A08),
        0xB04018, 0x240A06,
        0x000000, 0x3A1610, 0x2A0C06, 0xA04820, 0xE07030, 0xFFA040,
    }, UI_WF_AMBER, CLASSIC_STYLE },
    /* High contrast: white, yellow and pure colours on black, hard white
     * edges, for sunlight */
    [UI_THEME_CONTRAST] = { {
        0x000000, 0x000000, 0x000000, 0x101010, 0x101010, 0x202020, 0xFFFFFF, 0x808080,
        0xFFFFFF, 0xE0E0E0, 0x909090, 0x00FFFF, 0xFFFF00, 0x00FF40, 0xFF2020, 0xFF80FF,
        0x0050B0, 0x202020, 0x606060, 0x000000, 0x101010,
        TILES(0x505050, 0x202020, 0xFFFFFF, 0xFFFFFF, 0x808080),
        TILES(0x0070E0, 0x003080, 0x80C0FF, 0xFFFFFF, 0x2090FF),
        TILES(0xA07000, 0x503800, 0xFFE060, 0xFFFFFF, 0xC09000),
        TILES(0x181818, 0x080808, 0x303030, 0x606060, 0x181818),
        0x00C0FF, 0x303030,
        0x000000, 0xC0C0C0, 0x606060, 0xFFFFFF, 0xFFFFFF, 0xFFFF00,
    }, UI_WF_GREY, CLASSIC_STYLE },
    /* Phosphor: greens on black, as an old terminal */
    [UI_THEME_PHOSPHOR] = { {
        0x000400, 0x041008, 0x061208, 0x0C1E10, 0x081A0C, 0x102814, 0x1E5028, 0x123018,
        0x90FFA0, 0x40A050, 0x205828, 0x40FFA0, 0xE0FF60, 0x60FF60, 0xFF3030, 0x60D0C0,
        0x0E5A28, 0x0C2012, 0x1C5A2C, 0x041208, 0x0A2010,
        TILES(0x2A5A34, 0x0C1E10, 0x5AA060, 0x000400, 0x347040),
        TILES(0x30A050, 0x0C5020, 0x90F0A0, 0x001800, 0x40C060),
        TILES(0x90A020, 0x404808, 0xE0F080, 0x101800, 0xA8BC30),
        TILES(0x142A18, 0x081208, 0x1C3A20, 0x000400, 0x142A18),
        0x40D060, 0x103018,
        0x000000, 0x2A5A34, 0x183A20, 0x70E080, 0xC0FFC0, 0xE0FF60,
    }, UI_WF_GREEN, CLASSIC_STYLE },
};

static const char *const theme_keys[UI_THEMES_BUILT_IN] = { "classic", "night", "contrast", "phosphor" };

const char *ui_theme_key(int n)
{
    return n >= 0 && n < UI_THEMES_BUILT_IN ? theme_keys[n] : "card";
}

uint32_t ui_th[UI_ROLES] = {
    0x06090E, 0x101620, 0x111721, 0x1B2230, 0x161E2A, 0x222C3C, 0x2C3A4C, 0x1E2632,
    0xECF0F5, 0x788494, 0x404A5A, 0x40CEEC, 0xFFB840, 0x60DC8C, 0xF45048, 0x9678FF,
    0x0E6A80, 0x1C2533, 0x34445C, 0x121824, 0x1E2838,
    TILES(0x4A566C, 0x161C26, 0x7C8AA2, 0x020408, 0x5C6A84),
    TILES(0x4CA8F0, 0x144C9C, 0xA8D8FF, 0x04183C, 0x70BCF8),
    TILES(0xC88A28, 0x5C3C08, 0xFFD890, 0x2C1C04, 0xDCA040),
    TILES(0x262E3A, 0x12161E, 0x343C4A, 0x020408, 0x262E3A),
    0x3C78DC, 0x283240,
    0x000000, 0x4A5058, 0x404040, 0xCDCDDE, 0xF4F4FF, 0xFF7028,
};
uint8_t ui_th_wf = UI_WF_BLUE;
uint8_t ui_th_radius = UI_TILE_RADIUS_CLASSIC, ui_th_shape = UI_SHAPE_RAISED, ui_th_list = UI_LIST_LINES;

void ui_theme_use(const struct ui_theme *t)
{
    for (int i = 0; i < UI_ROLES; i++)
        ui_th[i] = t->c[i] & 0xFFFFFF;
    ui_th_wf = t->wf < UI_WF_N ? t->wf : UI_WF_BLUE;
    ui_th_radius = t->radius <= UI_TILE_RADIUS_MAX ? t->radius : UI_TILE_RADIUS_CLASSIC;
    ui_th_shape = t->shape < UI_SHAPE_N ? t->shape : UI_SHAPE_RAISED;
    ui_th_list = t->list < UI_LIST_N ? t->list : UI_LIST_LINES;
}

void ui_theme_get(struct ui_theme *t)
{
    *t = (struct ui_theme){ .wf = ui_th_wf, .radius = ui_th_radius, .shape = ui_th_shape, .list = ui_th_list };
    for (int i = 0; i < UI_ROLES; i++)
        t->c[i] = ui_th[i];
}

/* ------------------------------------------------------------ names */

static const char *const role_names[UI_ROLES] = {
    "background", "background_top", "panel", "panel_top", "key", "key_top", "edge", "edge_off",
    "text", "text_dim", "text_off", "accent", "adjust", "good", "tx", "data",
    "select", "unselect", "pressed", "popup", "popup_top",
    "tile_top", "tile_bottom", "tile_light", "tile_edge", "tile_pressed",
    "tile_on_top", "tile_on_bottom", "tile_on_light", "tile_on_edge", "tile_on_pressed",
    "tile_adj_top", "tile_adj_bottom", "tile_adj_light", "tile_adj_edge", "tile_adj_pressed",
    "tile_off_top", "tile_off_bottom", "tile_off_light", "tile_off_edge", "tile_off_pressed",
    "meter", "meter_off",
    "scope_bg", "scope_frame", "scope_grid", "scope_trace", "scope_trace_top", "scope_peak",
};

static const char *const wf_names[UI_WF_N] = { "blue", "amber", "green", "grey" };
static const char *const shape_names[UI_SHAPE_N] = { "raised", "flat" };
static const char *const list_names[UI_LIST_N] = { "lines", "tiles" };

const char *ui_shape_name(int shape)
{
    return shape_names[shape >= 0 && shape < UI_SHAPE_N ? shape : UI_SHAPE_RAISED];
}

const char *ui_list_name(int list)
{
    return list_names[list >= 0 && list < UI_LIST_N ? list : UI_LIST_LINES];
}

const char *ui_role_name(int role)
{
    return role >= 0 && role < UI_ROLES ? role_names[role] : 0;
}

const char *ui_wf_name(int wf)
{
    return wf >= 0 && wf < UI_WF_N ? wf_names[wf] : wf_names[0];
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* @s (@len bytes, any case) is @name */
static int same(const char *s, int len, const char *name)
{
    int i = 0;

    for (; i < len && name[i]; i++)
        if (lower(s[i]) != name[i])
            return 0;
    return i == len && !name[i];
}

int ui_role_find(const char *name, int len)
{
    for (int i = 0; i < UI_ROLES; i++)
        if (same(name, len, role_names[i]))
            return i;
    return -1;
}

/* @name among @names' @n: its number, -1 if none */
static int word_find(const char *name, int len, const char *const *names, int n)
{
    for (int i = 0; i < n; i++)
        if (same(name, len, names[i]))
            return i;
    return -1;
}

static int wf_find(const char *name, int len)
{
    return word_find(name, len, wf_names, UI_WF_N);
}

/* ------------------------------------------------------------ the waterfall */

static const struct ui_wf_stop wf_blue[] = {    /* the noise blue, signals light blue, cyan, white */
    { 0, 0x0C1490 }, { 60, 0x1A2CC8 }, { 110, 0x2A56EC }, { 160, 0x40B4F8 }, { 210, 0xB4F4FF }, { 255, 0xFFFFFF },
};
static const struct ui_wf_stop wf_amber[] = {   /* dark red to amber: Night's */
    { 0, 0x0C0000 }, { 60, 0x2A0400 }, { 110, 0x601000 }, { 160, 0xA83000 }, { 210, 0xE87020 }, { 255, 0xFFB050 },
};
static const struct ui_wf_stop wf_green[] = {
    { 0, 0x000C00 }, { 60, 0x002A08 }, { 110, 0x006018 }, { 160, 0x20B040 }, { 210, 0x90F0A0 }, { 255, 0xE0FFE0 },
};
static const struct ui_wf_stop wf_grey[] = {
    { 0, 0x080808 }, { 60, 0x242424 }, { 110, 0x4C4C4C }, { 160, 0x909090 }, { 210, 0xD0D0D0 }, { 255, 0xFFFFFF },
};

static const struct ui_wf_stop wf_rainbow[] = { /* dark blue, blue, green, yellow, red: by hue, not by brightness */
    { 0, 0x000018 }, { 60, 0x001C80 }, { 110, 0x0078C8 }, { 160, 0x18C060 }, { 210, 0xF4E020 }, { 255, 0xFF2810 },
};

const struct ui_wf_stop *ui_wf_stops(int wf, int *n)
{
    static const struct ui_wf_stop *const all[UI_WF_RAINBOW + 1] = { wf_blue, wf_amber, wf_green, wf_grey, wf_rainbow };

    *n = 6;
    return all[wf >= 0 && wf <= UI_WF_RAINBOW ? wf : 0];
}

/* ------------------------------------------------------------ contrast */

/* sRGB's 0..255 as linear light, x65535 (WCAG 2's formula, worked out
 * once: no floats on the radio) */
static const uint16_t lin[256] = {
    0, 20, 40, 60, 80, 99, 119, 139, 159, 179, 199, 219,
    241, 264, 288, 313, 340, 367, 396, 427, 458, 491, 526, 562,
    599, 637, 677, 718, 761, 805, 851, 898, 947, 997, 1048, 1101,
    1156, 1212, 1270, 1330, 1391, 1453, 1517, 1583, 1651, 1720, 1790, 1863,
    1937, 2013, 2090, 2170, 2250, 2333, 2418, 2504, 2592, 2681, 2773, 2866,
    2961, 3058, 3157, 3258, 3360, 3464, 3570, 3678, 3788, 3900, 4014, 4129,
    4247, 4366, 4488, 4611, 4736, 4864, 4993, 5124, 5257, 5392, 5530, 5669,
    5810, 5953, 6099, 6246, 6395, 6547, 6700, 6856, 7014, 7174, 7335, 7500,
    7666, 7834, 8004, 8177, 8352, 8528, 8708, 8889, 9072, 9258, 9445, 9635,
    9828, 10022, 10219, 10417, 10619, 10822, 11028, 11235, 11446, 11658, 11873, 12090,
    12309, 12530, 12754, 12980, 13209, 13440, 13673, 13909, 14146, 14387, 14629, 14874,
    15122, 15371, 15623, 15878, 16135, 16394, 16656, 16920, 17187, 17456, 17727, 18001,
    18277, 18556, 18837, 19121, 19407, 19696, 19987, 20281, 20577, 20876, 21177, 21481,
    21787, 22096, 22407, 22721, 23038, 23357, 23678, 24002, 24329, 24658, 24990, 25325,
    25662, 26001, 26344, 26688, 27036, 27386, 27739, 28094, 28452, 28813, 29176, 29542,
    29911, 30282, 30656, 31033, 31412, 31794, 32179, 32567, 32957, 33350, 33745, 34143,
    34544, 34948, 35355, 35764, 36176, 36591, 37008, 37429, 37852, 38278, 38706, 39138,
    39572, 40009, 40449, 40891, 41337, 41785, 42236, 42690, 43147, 43606, 44069, 44534,
    45002, 45473, 45947, 46423, 46903, 47385, 47871, 48359, 48850, 49344, 49841, 50341,
    50844, 51349, 51858, 52369, 52884, 53401, 53921, 54445, 54971, 55500, 56032, 56567,
    57105, 57646, 58190, 58737, 59287, 59840, 60396, 60955, 61517, 62082, 62650, 63221,
    63795, 64372, 64952, 65535,
};

uint32_t ui_luminance(uint32_t rgb)
{
    return (2126u * lin[rgb >> 16 & 0xFF] + 7152u * lin[rgb >> 8 & 0xFF] + 722u * lin[rgb & 0xFF] + 5000u) /
           10000u;
}

int ui_contrast(uint32_t a, uint32_t b)
{
    /* x4, so that 0.05 is whole: 13107 = 0.05 x 65535 x 4 */
    uint32_t la = 4u * ui_luminance(a) + 13107u, lb = 4u * ui_luminance(b) + 13107u;

    if (la < lb) {
        uint32_t t = la;

        la = lb;
        lb = t;
    }
    return (int)((la * 100u + lb / 2) / lb);
}

/* the roles text and the TX tag are drawn on */
static const uint8_t text_on[] = { UIR_BG0, UIR_BG1, UIR_PANEL, UIR_PANEL_HI, UIR_KEY, UIR_KEY_HI,
                                   UIR_POPUP, UIR_POPUP_HI };
static const uint8_t tx_on[] = { UIR_BG0, UIR_BG1, UIR_PANEL, UIR_PANEL_HI };
static const uint8_t backgrounds[] = { UIR_BG0, UIR_BG1, UIR_PANEL, UIR_PANEL_HI, UIR_KEY, UIR_KEY_HI,
                                       UIR_POPUP, UIR_POPUP_HI, UIR_FG };

static int text_ok(const struct ui_theme *t)
{
    for (unsigned i = 0; i < sizeof text_on; i++)
        if (ui_contrast(t->c[UIR_FG], t->c[text_on[i]]) < UI_MIN_TEXT_CONTRAST)
            return 0;
    return 1;
}

static int apart(uint32_t a, uint32_t b)
{
    int d = 0;

    for (int sh = 0; sh <= 16; sh += 8) {
        int x = (int)(a >> sh & 0xFF) - (int)(b >> sh & 0xFF);

        d += x < 0 ? -x : x;
    }
    return d;
}

static int tx_ok(const struct ui_theme *t)
{
    for (unsigned i = 0; i < sizeof tx_on; i++)
        if (ui_contrast(t->c[UIR_RED], t->c[tx_on[i]]) < UI_MIN_TX_CONTRAST)
            return 0;
    return apart(t->c[UIR_RED], t->c[UIR_FG]) >= UI_MIN_TX_APART;
}

static void classic(struct ui_theme *t, const uint8_t *roles, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        t->c[roles[i]] = ui_themes[UI_THEME_CLASSIC].c[roles[i]];
}

int ui_theme_check(struct ui_theme *t)
{
    int fixed = 0;

    if (t->wf >= UI_WF_N)
        t->wf = UI_WF_BLUE;
    if (t->radius > UI_TILE_RADIUS_MAX)
        t->radius = UI_TILE_RADIUS_CLASSIC;
    if (t->shape >= UI_SHAPE_N)
        t->shape = UI_SHAPE_RAISED;
    if (t->list >= UI_LIST_N)
        t->list = UI_LIST_LINES;
    if (!text_ok(t)) {
        classic(t, backgrounds, sizeof backgrounds);
        fixed |= UI_FIX_TEXT;
    }
    if (!tx_ok(t)) {
        t->c[UIR_RED] = ui_themes[UI_THEME_CLASSIC].c[UIR_RED];
        fixed |= UI_FIX_TX;
        if (!tx_ok(t)) {                /* not on these backgrounds: Classic's, which pass */
            classic(t, backgrounds, sizeof backgrounds);
            fixed |= UI_FIX_TEXT;
        }
    }
    return fixed;
}

/* ------------------------------------------------------------ .THM files */

static int space(char c)
{
    return c == ' ' || c == '\t';
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
           c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* one line (@s, @n bytes, no line end): 1 a role or the waterfall set, 0
 * blank or a comment, 2 an unknown name, -1 bad */
static int one_line(const char *s, int n, struct ui_theme *t)
{
    int a = 0, b, eq, v0, v1, role;

    while (a < n && space(s[a]))
        a++;
    while (n > a && space(s[n - 1]))
        n--;
    if (a == n || s[a] == '#')
        return 0;
    if (n - a > UI_THM_LINE)
        return -1;
    for (int i = a; i < n; i++)
        if ((unsigned char)s[i] < 0x20 && s[i] != '\t')
            return -1;                  /* a control byte */
    for (eq = a; eq < n && s[eq] != '='; eq++)
        ;
    if (eq == n)
        return -1;
    for (b = eq; b > a && space(s[b - 1]); b--)
        ;
    for (v0 = eq + 1; v0 < n && space(s[v0]); v0++)
        ;
    for (v1 = v0; v1 < n && !space(s[v1]); v1++)
        ;
    /* after the value: nothing, or spaces and a comment */
    {
        int c = v1;

        while (c < n && space(s[c]))
            c++;
        if (c < n && (s[c] != '#' || c == v1))
            return -1;
    }
    if (b == a || v0 == v1)
        return -1;                      /* no name, or no value */
    if (same(s + a, b - a, "waterfall")) {
        int w = wf_find(s + v0, v1 - v0);

        if (w < 0)
            return -1;
        t->wf = (uint8_t)w;
        return 1;
    }
    if (same(s + a, b - a, "tile_radius")) {    /* 0..UI_TILE_RADIUS_MAX, decimal */
        int r = 0;

        if (v1 - v0 > 2)
            return -1;
        for (int i = v0; i < v1; i++) {
            if (s[i] < '0' || s[i] > '9')
                return -1;
            r = r * 10 + (s[i] - '0');
        }
        if (r > UI_TILE_RADIUS_MAX)
            return -1;
        t->radius = (uint8_t)r;
        return 1;
    }
    if (same(s + a, b - a, "tile_shape") || same(s + a, b - a, "list_style")) {
        int shape = same(s + a, b - a, "tile_shape"),
            w = shape ? word_find(s + v0, v1 - v0, shape_names, UI_SHAPE_N)
                      : word_find(s + v0, v1 - v0, list_names, UI_LIST_N);

        if (w < 0)
            return -1;
        if (shape)
            t->shape = (uint8_t)w;
        else
            t->list = (uint8_t)w;
        return 1;
    }
    if (v1 - v0 != 7 || s[v0] != '#')
        return (role = ui_role_find(s + a, b - a)) < 0 ? 2 : -1;
    {
        uint32_t c = 0;

        for (int i = v0 + 1; i < v1; i++) {
            int h = hex(s[i]);

            if (h < 0)
                return -1;
            c = c << 4 | (uint32_t)h;
        }
        if ((role = ui_role_find(s + a, b - a)) < 0)
            return 2;
        t->c[role] = c;
    }
    return 1;
}

int ui_thm_parse(const char *text, int len, struct ui_theme *t, struct ui_thm_result *r)
{
    int at = 0, line = 0, any = 0;

    *t = ui_themes[UI_THEME_CLASSIC];
    *r = (struct ui_thm_result){ 0 };
    if (!text || len <= 0 || len > UI_THM_MAX)
        return -1;
    for (int i = 0; i < len; i++)
        if (!text[i])
            return -1;                  /* binary */
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF)
        at = 3;
    while (at < len) {
        int end = at, n, k;

        while (end < len && text[end] != '\n')
            end++;
        n = end - at;
        if (n && text[at + n - 1] == '\r')
            n--;
        line++;
        k = one_line(text + at, n, t);
        if (k == 1) {
            r->set++;
            any = 1;
        } else if (k == 2) {
            r->unknown++;
        } else if (k < 0) {
            if (!r->bad++)
                r->first_bad = line;
        }
        at = end + 1;
    }
    if (!any) {
        *t = ui_themes[UI_THEME_CLASSIC];
        return -1;
    }
    r->fixed = ui_theme_check(t);
    return 0;
}

/* @s onto @out at *@at (room @size, one byte kept for the NUL); 0 if it did not fit */
static int put(char *out, int size, int *at, const char *s)
{
    while (*s) {
        if (*at >= size - 1) {
            out[*at] = 0;               /* a string still, cut */
            return 0;
        }
        out[(*at)++] = *s++;
    }
    return 1;
}

int ui_thm_write(const struct ui_theme *t, const char *title, char *out, int size)
{
    static const char digits[] = "0123456789ABCDEF";
    int at = 0;

    if (size < 1)
        return -1;
    out[0] = 0;
    if (!put(out, size, &at, "# ShackBox theme") || (title && *title && (!put(out, size, &at, ": ") ||
        !put(out, size, &at, title))) || !put(out, size, &at, "\r\n# role=#RRGGBB, see docs/THEMES.md\r\n"))
        return -1;
    for (int i = 0; i < UI_ROLES; i++) {
        char v[12] = "=#000000\r\n";

        for (int k = 0; k < 6; k++)
            v[2 + k] = digits[t->c[i] >> (20 - 4 * k) & 0xF];
        if (!put(out, size, &at, role_names[i]) || !put(out, size, &at, v))
            return -1;
    }
    if (!put(out, size, &at, "waterfall=") || !put(out, size, &at, ui_wf_name(t->wf)) ||
        !put(out, size, &at, "\r\n"))
        return -1;
    {
        int r = t->radius <= UI_TILE_RADIUS_MAX ? t->radius : UI_TILE_RADIUS_CLASSIC;
        char v[3];
        int k = 0;

        if (r >= 10)
            v[k++] = (char)('0' + r / 10);
        v[k++] = (char)('0' + r % 10);
        v[k] = 0;
        if (!put(out, size, &at, "tile_radius=") || !put(out, size, &at, v) ||
            !put(out, size, &at, "\r\ntile_shape=") || !put(out, size, &at, ui_shape_name(t->shape)) ||
            !put(out, size, &at, "\r\nlist_style=") || !put(out, size, &at, ui_list_name(t->list)) ||
            !put(out, size, &at, "\r\n"))
            return -1;
    }
    out[at] = 0;
    return at;
}
