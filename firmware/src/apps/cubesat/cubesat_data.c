/* CUBESAT.BIN's data: see cubesat_data.h. No screen or radio calls, no
 * transmit code; formatting is done by hand (no printf), as the other
 * card code is. */
#include "cubesat_data.h"

/* ------------------------------------------------------- small helpers */

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* the next word of l[*i..n): its start, length (0 at the end) */
static int word(const char *l, int n, int *i, int *len)
{
    int s;

    while (*i < n && is_space(l[*i]))
        (*i)++;
    s = *i;
    while (*i < n && !is_space(l[*i]))
        (*i)++;
    *len = *i - s;
    return s;
}

static int upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* a string appended to out[*at..cap); *at advances (even past cap, so the
 * caller can tell it did not fit) */
static void put_str(char *out, int cap, int *at, const char *s)
{
    for (; *s; s++) {
        if (*at < cap)
            out[*at] = *s;
        (*at)++;
    }
}

static void put_char(char *out, int cap, int *at, char c)
{
    if (*at < cap)
        out[*at] = c;
    (*at)++;
}

/* an unsigned decimal appended */
static void put_u(char *out, int cap, int *at, uint32_t v)
{
    char tmp[10];
    int k = 0;

    do {
        tmp[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && k < (int)sizeof tmp);
    while (k)
        put_char(out, cap, at, tmp[--k]);
}

/* ------------------------------------------------------------- settings */

void cube_cfg_defaults(struct cube_cfg *c)
{
    c->centre_hz = CUBE_CENTRE_DEF;
    c->scrambled = 1;
    c->loop_bw = CUBE_LOOP_DEF;
    c->save = 1;
}

/* a line "key=value": the key matched (case folded), the value an int */
static int field(const char *l, int n, const char *key, int *val)
{
    int i = 0, k = 0, v = 0, neg = 0, any = 0;

    while (i < n && is_space(l[i]))
        i++;
    for (k = 0; key[k]; k++) {
        if (i >= n || upper(l[i]) != upper(key[k]))
            return 0;
        i++;
    }
    while (i < n && is_space(l[i]))
        i++;
    if (i >= n || l[i] != '=')
        return 0;
    i++;
    while (i < n && is_space(l[i]))
        i++;
    if (i < n && (l[i] == '-' || l[i] == '+')) {
        neg = l[i] == '-';
        i++;
    }
    for (; i < n && l[i] >= '0' && l[i] <= '9'; i++) {
        v = v * 10 + (l[i] - '0');
        any = 1;
        if (v > 1000000)
            v = 1000000;
    }
    if (!any)
        return 0;
    *val = neg ? -v : v;
    return 1;
}

int cube_cfg_parse(const char *bytes, int len, struct cube_cfg *c)
{
    int i = 0, ok = 0;

    while (i < len) {
        int s = i, v;

        while (i < len && bytes[i] != '\n')
            i++;
        {
            const char *l = bytes + s;
            int n = i - s;

            if (n && (l[0] == '#' || l[0] == ';')) {
                /* a comment */
            } else if (field(l, n, "centre", &v) || field(l, n, "center", &v)) {
                c->centre_hz = clampi(v, CUBE_CENTRE_LO, CUBE_CENTRE_HI);
                ok++;
            } else if (field(l, n, "scramble", &v)) {
                c->scrambled = v != 0;
                ok++;
            } else if (field(l, n, "loopbw", &v)) {
                c->loop_bw = clampi(v, CUBE_LOOP_LO, CUBE_LOOP_HI);
                ok++;
            } else if (field(l, n, "save", &v)) {
                c->save = v != 0;
                ok++;
            }
        }
        i++;                            /* past the newline */
    }
    return ok;
}

int cube_cfg_format(char *out, int cap, const struct cube_cfg *c)
{
    int at = 0;

    put_str(out, cap, &at, "# ShackBox CUBESAT settings\ncentre=");
    put_u(out, cap, &at, (uint32_t)clampi(c->centre_hz, CUBE_CENTRE_LO, CUBE_CENTRE_HI));
    put_str(out, cap, &at, "\nscramble=");
    put_char(out, cap, &at, c->scrambled ? '1' : '0');
    put_str(out, cap, &at, "\nloopbw=");
    put_u(out, cap, &at, (uint32_t)clampi(c->loop_bw, CUBE_LOOP_LO, CUBE_LOOP_HI));
    put_str(out, cap, &at, "\nsave=");
    put_char(out, cap, &at, c->save ? '1' : '0');
    put_char(out, cap, &at, '\n');
    return at <= cap ? at : 0;
}

/* ------------------------------------------------------- the satellites */

static const char *const mode_names[] = { "", "FM", "USB", "LSB", "CW", "AM" };

const char *cube_mode_name(int mode)
{
    return mode > 0 && mode < (int)(sizeof mode_names / sizeof mode_names[0]) ? mode_names[mode] : "";
}

static int mode_of(const char *l, int s, int len)
{
    for (int m = 1; m < (int)(sizeof mode_names / sizeof mode_names[0]); m++) {
        const char *w = mode_names[m];
        int k;

        for (k = 0; k < len && w[k]; k++)
            if (upper(l[s + k]) != w[k])
                break;
        if (k == len && !w[k])
            return m;
    }
    return -1;
}

int cube_sat_line(const char *l, int n, uint32_t *cat, uint32_t *down_hz, int *mode, char *name)
{
    int i = 0, s, len, m;
    uint64_t hz = 0;
    uint32_t c = 0;
    int dec = -1, any = 0;

    name[0] = 0;
    s = word(l, n, &i, &len);
    if (!len || l[s] == '#' || l[s] == ';')
        return 0;
    /* the NORAD number (up to 6 digits) */
    if (len > 6)
        return -1;
    for (int k = 0; k < len; k++) {
        if (l[s + k] < '0' || l[s + k] > '9')
            return -1;
        c = c * 10 + (uint32_t)(l[s + k] - '0');
    }
    /* the downlink, MHz with up to 6 decimals */
    s = word(l, n, &i, &len);
    if (!len || len > 12)
        return -1;
    for (int k = 0; k < len; k++) {
        char ch = l[s + k];

        if (ch == '.') {
            if (dec >= 0)
                return -1;
            dec = 0;
            continue;
        }
        if (ch < '0' || ch > '9')
            return -1;
        hz = hz * 10 + (uint64_t)(ch - '0');
        any = 1;
        if (dec >= 0 && ++dec > 6)
            return -1;
    }
    if (!any)
        return -1;
    for (int k = dec < 0 ? 0 : dec; k < 6; k++)        /* MHz -> Hz */
        hz *= 10;
    if (hz == 0 || hz > 2000000000ull)
        return -1;
    /* the mode */
    s = word(l, n, &i, &len);
    if (!len)
        return -1;
    m = mode_of(l, s, len);
    if (m < 0)
        return -1;
    /* the name (the rest, up to CUBE_NAME - 1) */
    s = word(l, n, &i, &len);
    {
        int k = 0;

        for (; k < len && k < CUBE_NAME - 1; k++)
            name[k] = l[s + k];
        name[k] = 0;
    }
    *cat = c;
    *down_hz = (uint32_t)hz;
    *mode = m;
    return 1;
}

void cube_sats_parse(const char *bytes, int len, struct cube_sat_list *out)
{
    int i = 0;

    out->n = 0;
    out->lines = 0;
    out->bad = 0;
    out->more = 0;
    while (i < len) {
        int s = i, r;
        uint32_t cat, hz;
        int mode;
        char name[CUBE_NAME];

        while (i < len && bytes[i] != '\n')
            i++;
        r = cube_sat_line(bytes + s, i - s, &cat, &hz, &mode, name);
        if (r == 1) {
            out->lines++;
            if (out->n < CUBE_SAT_MAX) {
                struct cube_sat *e = &out->e[out->n++];
                int k = 0;

                for (; name[k]; k++)
                    e->name[k] = name[k];
                e->name[k] = 0;
                e->down_hz = hz;
                e->catalog = cat;
                e->mode = (uint8_t)mode;
            } else {
                out->more = 1;
            }
        } else if (r < 0) {
            out->bad++;
        }
        i++;
    }
}

uint32_t cube_tune_dial(uint32_t down_hz, int centre_hz)
{
    uint32_t c;

    centre_hz = clampi(centre_hz, CUBE_CENTRE_LO, CUBE_CENTRE_HI);
    c = (uint32_t)centre_hz;
    if (down_hz <= c)
        return 0;
    return down_hz - c;
}

/* ------------------------------------------------------------- frames */

void cube_frames_clear(struct cube_frames *s)
{
    s->n = 0;
    s->head = 0;
    s->total = 0;
    for (int i = 0; i < CUBE_FR_MAX; i++) {
        s->f[i].text[0] = 0;
        s->f[i].seq = 0;
    }
}

void cube_frames_add(struct cube_frames *s, const char *tnc2, int32_t offset_dhz, const char *sat)
{
    struct cube_frame *f = &s->f[s->head % CUBE_FR_MAX];
    int k = 0;

    for (; tnc2 && tnc2[k] && k < CUBE_TNC2_MAX - 1; k++)
        f->text[k] = tnc2[k];
    f->text[k] = 0;
    f->offset_dhz = offset_dhz;
    k = 0;
    for (; sat && sat[k] && k < CUBE_NAME - 1; k++)
        f->sat[k] = sat[k];
    f->sat[k] = 0;
    s->total++;
    f->seq = s->total;
    s->head = (s->head + 1) % CUBE_FR_MAX;
    if (s->n < CUBE_FR_MAX)
        s->n++;
}

const struct cube_frame *cube_frames_at(const struct cube_frames *s, int i)
{
    int k;

    if (i < 0 || i >= s->n)
        return 0;
    /* 0 the newest: the slot before head, going back */
    k = (s->head - 1 - i + 2 * CUBE_FR_MAX) % CUBE_FR_MAX;
    return &s->f[k];
}

/* ------------------------------------------------------------- the card */

int cube_record(char *out, int cap, const struct cube_frame *f)
{
    int at = 0;
    int32_t o = f->offset_dhz;

    put_u(out, cap, &at, f->seq);
    put_char(out, cap, &at, '\t');
    put_str(out, cap, &at, f->sat[0] ? f->sat : "-");
    put_char(out, cap, &at, '\t');
    put_char(out, cap, &at, o < 0 ? '-' : '+');
    if (o < 0)
        o = -o;
    put_u(out, cap, &at, (uint32_t)(o / 10));
    put_char(out, cap, &at, '.');
    put_char(out, cap, &at, (char)('0' + o % 10));
    put_str(out, cap, &at, "Hz\t");
    put_str(out, cap, &at, f->text);
    put_char(out, cap, &at, '\n');
    return at <= cap ? at : 0;
}

int cube_rotate_due(uint32_t size, uint32_t add)
{
    return size + add > CUBE_FILE_MAX;
}
