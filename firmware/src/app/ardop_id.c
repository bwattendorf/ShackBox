/* ARDOP's station identification in Morse: see ardop_id.h */
#include "ardop_id.h"
#include "lib.h"

/* International Morse (ITU-R M.1677-1): the letters, the digits and the
 * slash, dots and dashes */
static const char *morse(char c)
{
    static const char *const letters[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    };
    static const char *const digits[10] = {
        "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
    };

    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z')
        return letters[c - 'A'];
    if (c >= '0' && c <= '9')
        return digits[c - '0'];
    if (c == '/')
        return "-..-.";
    return 0;
}

/* sin(2 pi k / 8), Q15: 1500 Hz at 12 kHz */
static const int16_t sine8[8] = { 0, 23170, 32767, 23170, 0, -23170, -32767, -23170 };
/* 0.5 - 0.5 cos(pi (i + 0.5) / ARDOP_ID_EDGE), Q15: the rise (and, read
 * backwards, the fall) */
static const int16_t edge[ARDOP_ID_EDGE] = {
    6, 51, 140, 274, 453, 675, 940, 1247, 1596, 1985,
    2414, 2881, 3386, 3925, 4499, 5106, 5743, 6410, 7104, 7823,
    8566, 9330, 10114, 10915, 11730, 12559, 13398, 14245, 15098, 15955,
    16812, 17669, 18522, 19369, 20208, 21037, 21852, 22653, 23437, 24201,
    24944, 25663, 26357, 27024, 27661, 28268, 28842, 29381, 29886, 30353,
    30782, 31171, 31520, 31827, 32092, 32314, 32493, 32627, 32716, 32761,
};

int ardop_id_begin(struct ardop_id *d, const char *call)
{
    int n = 0, chars = 0;
    uint32_t units = 0;

    memset(d, 0, sizeof *d);
    if (!call || !*call)
        return -1;
    for (const char *c = call; *c; c++) {
        const char *m = morse(*c);

        if (!m || ++chars > ARDOP_ID_CALL_MAX) {
            memset(d, 0, sizeof *d);
            return -1;
        }
        if (n)                          /* between letters: 3 units */
            d->el[n - 1] = (uint8_t)(d->el[n - 1] + 2);
        for (; *m; m++) {
            d->el[n++] = (uint8_t)(0x80 | (*m == '-' ? 3 : 1));
            d->el[n++] = 1;             /* between the marks of a letter */
        }
    }
    n--;                                /* no space after the last mark */
    d->n_el = n;
    for (int i = 0; i < n; i++)
        units += d->el[i] & 0x7F;
    d->total = units * ARDOP_ID_UNIT;
    return (int)d->total;
}

int ardop_id_samples(const char *call)
{
    struct ardop_id d;

    return ardop_id_begin(&d, call);
}

int ardop_id_read(struct ardop_id *d, int16_t *out, int n)
{
    int k = 0;

    while (k < n && d->at < d->n_el) {
        uint32_t len = (uint32_t)(d->el[d->at] & 0x7F) * ARDOP_ID_UNIT;

        if (d->el[d->at] & 0x80) {      /* a mark: the tone, its edges shaped */
            uint32_t i = d->in, back = len - 1 - i;
            int32_t g = i < ARDOP_ID_EDGE ? edge[i] : back < ARDOP_ID_EDGE ? edge[back] : 32767;
            int32_t s = (int32_t)sine8[d->done & 7] * ARDOP_ID_LEVEL >> 15;

            out[k] = (int16_t)(s * g >> 15);
        } else {
            out[k] = 0;
        }
        k++;
        d->done++;
        if (++d->in >= len) {
            d->in = 0;
            d->at++;
        }
    }
    return k;
}
