/* Decoded Morse words put right: see cw_fix.h */
#include <string.h>
#include "cw_coach.h"
#include "cw_fix.h"

static const char *const letters[26] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
    "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
};
static const char *const digits[10] = {
    "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
};

#define SOUND 80                        /* the longest looked at, with its gaps */
#define FAR   99

/* @w as it sounds: '.', '-', '|' between characters, ' ' between words, '*'
 * a character not read; its length, or -1: too long, or a character with no
 * code here */
static int sound(const char *w, char *s)
{
    int n = 0, gap = 0;

    for (; *w; w++) {
        const char *c;

        if (*w == ' ') {
            gap = ' ';
            continue;
        }
        c = *w >= 'A' && *w <= 'Z' ? letters[*w - 'A'] : *w >= '0' && *w <= '9' ? digits[*w - '0']
            : *w == '/' ? "-..-." : *w == '*' ? "*" : 0;
        if (!c || n + 8 > SOUND)
            return -1;
        if (n)
            s[n++] = gap ? (char)gap : '|';
        gap = 0;
        while (*c)
            s[n++] = *c++;
    }
    return n;
}

static int is_gap(char c)
{
    return c == '|' || c == ' ';
}

static int elements(const char *s, int n)
{
    int k = 0;

    for (int i = 0; i < n; i++)
        k += s[i] == '.' || s[i] == '-';
    return k;
}

static void least(unsigned char *to, int v)
{
    if (v < *to)
        *to = (unsigned char)v;
}

int cw_fix_far(const char *got, const char *want, int most)
{
    char a[SOUND], b[SOUND];
    unsigned char now[SOUND + 1], next[SOUND + 1];
    int na = sound(got, a), nb = sound(want, b), d, stars = 0;

    if (na <= 0 || nb <= 0)
        return most + 1;
    for (int i = 0; i < na; i++)
        stars += a[i] == '*';
    d = elements(a, na) - elements(b, nb);
    if (d * 3 > most || (!stars && -d * 3 > most))
        return most + 1;                /* most words end here: cheap */
    now[0] = 0;
    for (int j = 1; j <= nb; j++)
        now[j] = (unsigned char)(now[j - 1] + (is_gap(b[j - 1]) ? 1 : 3) > FAR ? FAR : now[j - 1] + (is_gap(b[j - 1]) ? 1 : 3));
    for (int i = 0; i < na; i++) {
        int low = FAR;

        memset(next, FAR, sizeof next);
        for (int j = 0; j <= nb; j++) {
            if (now[j] > most)
                continue;
            if (a[i] == '*') {          /* any one character, or two with no gap heard between */
                int two = 0;

                for (int k = j; k < nb && b[k] != ' ' && (two += b[k] == '|') < 2; k++)
                    if (!is_gap(b[k]))
                        least(&next[k + 1], now[j] + 2 + two);
                continue;
            }
            least(&next[j], now[j] + (is_gap(a[i]) ? 1 : 3));
            if (j < nb && a[i] == b[j])
                least(&next[j + 1], now[j]);
            else if (j < nb && is_gap(a[i]) == is_gap(b[j]))
                least(&next[j + 1], now[j] + (is_gap(b[j]) ? 1 : 3));
        }
        for (int j = 0; j <= nb; j++) {
            if (j)
                least(&next[j], next[j - 1] + (is_gap(b[j - 1]) ? 1 : 3));
            if (next[j] < low)
                low = next[j];
        }
        if (low > most)
            return most + 1;
        memcpy(now, next, sizeof now);
    }
    return now[nb] > most ? most + 1 : now[nb];
}

/* What the coach acts on, and how far off each may be: gaps only, never a
 * wrong dot (a report or an end that was not sent must not be made up). The
 * ends 1: "VA" is a state, not SK. */
static const struct {
    const char *word;
    unsigned char most;
} acted[] = {
    { "CQ", 2 }, { "5NN", 2 }, { "599", 2 }, { "579", 2 }, { "559", 2 }, { "NAME", 2 }, { "QTH", 2 },
    { "AGN", 2 }, { "QRS", 2 }, { "QRZ", 2 }, { "73", 1 }, { "BK", 1 }, { "SK", 1 },
};
#define ACTED (int)(sizeof acted / sizeof acted[0])

/* words that are right as they are, though near one of the above, or one that others run into */
static const char *const good[] = {
    "DE", "K", "KN", "TU", "UR", "RST", "R", "TNX", "OP", "ES", "HR", "IS", "HERE", "GM", "GA", "GE", "OM", "FB",
    "PSE", "FER", "CALL", "RPT", "CL", "TEST", "MARS", "MATH", "NR", "HW", "CPY", "WX", "ANT", "PWR", "RIG",
};

static int same(const char *a, const char *b)
{
    return !strcmp(a, b);
}

static int is_report(const char *w)
{
    if (strlen(w) != 3 || w[0] < '1' || w[0] > '5')
        return 0;
    return (w[1] == 'N' || (w[1] >= '1' && w[1] <= '9')) && (w[2] == 'N' || (w[2] >= '1' && w[2] <= '9'));
}

static int is_call(const char *w)
{
    return cw_coach_is_call(w, (int)strlen(w));
}

static int known(const char *w)
{
    for (int i = 0; i < ACTED; i++)
        if (same(w, acted[i].word))
            return 1;
    for (int i = 0; i < (int)(sizeof good / sizeof good[0]); i++)
        if (same(w, good[i]))
            return 1;
    return is_report(w);
}

static void put(char *to, int cap, const char *from)
{
    int i = 0;

    for (; from[i] && i < cap - 1; i++)
        to[i] = from[i];
    to[i] = 0;
}

/* @got is the call @want, sent or read badly. A call that is one as it
 * stands may differ in its gaps only: K1ABD is not K1ABC sent badly */
static int is_that_call(const char *got, int joined, const char *want)
{
    int most;

    if (!want[0])
        return 0;
    most = !joined && is_call(got) ? 2 : strlen(want) >= 5 ? 4 : 2;
    return cw_fix_far(got, want, most) <= most;
}

/* two run together: 1 if @a, @n characters of a word, may stand alone and so may what follows */
static int split(const char *w, const char *mine, const char *theirs, char *out, int cap, char *rest)
{
    char a[CWC_TEXT];
    int len = (int)strlen(w);

    for (int n = 2; n < len; n++) {
        const char *b = w + n;
        int first, second;

        if (n >= (int)sizeof a || n >= cap)
            break;
        memcpy(a, w, (size_t)n);
        a[n] = 0;
        first = same(a, "CQ") || same(a, "DE") || same(a, "UR") || same(a, "RST") || same(a, "TNX") || is_report(a) ||
                (mine[0] && same(a, mine)) || (theirs[0] && same(a, theirs));
        second = known(b) || (is_that_call(a, 0, mine) && cw_fix_far(b, "DE", 2) <= 2) || (mine[0] && same(b, mine)) || is_call(b) || (!strncmp(a, b, (size_t)n) && len >= 2 * n);
        if (first && second) {
            put(out, cap, a);
            put(rest, CWC_TEXT, b);
            return 1;
        }
    }
    return 0;
}

int cw_fix_word(const char *const *w, int n, const char *mine, const char *theirs, int free, char *out, int cap,
                char *rest)
{
    char j[3 * CWC_TEXT + 3];
    int best = FAR, used = 1, at = 0;

    put(out, cap, w[0]);
    rest[0] = 0;
    if (same(w[0], mine) || same(w[0], theirs) || known(w[0]))
        return 1;
    /* an end with too long a gap: K alone would be one too, but not after these */
    if (n > 1 && same(w[1], "K") && (same(w[0], "S") || same(w[0], "B")) && !free) {
        put(out, cap, w[0][0] == 'S' ? "SK" : "BK");
        return 2;
    }
    /* one word, then two and three with the gaps between them */
    for (int k = 1; k <= n && k <= 3; k++) {
        int len = (int)strlen(w[k - 1]);

        if (len >= CWC_TEXT || (k > 1 && (same(w[k - 1], "DE") || same(w[k - 1], "K") || same(w[k - 1], "KN"))))
            break;                      /* a word of its own, never part of another */
        if (k > 1)
            j[at++] = ' ';
        memcpy(j + at, w[k - 1], (size_t)len + 1);
        at += len;
        if (is_that_call(j, k > 1, mine)) {
            put(out, cap, mine);
            return k;
        }
        if (is_that_call(j, k > 1, theirs)) {
            put(out, cap, theirs);
            return k;
        }
        if (free || (k == 1 && is_call(j)))
            continue;
        for (int i = 0; i < ACTED; i++) {
            int far = cw_fix_far(j, acted[i].word, acted[i].most);

            if (far <= acted[i].most && far < best) {
                best = far;
                used = k;
                put(out, cap, acted[i].word);
            }
        }
        /* DE is short: only with a call after it */
        if (k < n && is_call(w[k]) && cw_fix_far(j, "DE", 2) < best && cw_fix_far(j, "DE", 2) <= 2) {
            best = cw_fix_far(j, "DE", 2);
            used = k;
            put(out, cap, "DE");
        }
    }
    if (best < FAR)
        return used;
    if (!free)
        split(w[0], mine, theirs, out, cap, rest);
    return 1;
}

int cw_fix_merge(const char *a, const char *b, char *out, int cap)
{
    int i = 0;

    for (; a[i] && b[i] && i < cap - 1; i++) {
        if (a[i] != b[i] && a[i] != '*' && b[i] != '*')
            return 0;
        out[i] = a[i] == '*' ? b[i] : a[i];
    }
    out[i] = 0;
    return !a[i] && !b[i] && is_call(out);
}
