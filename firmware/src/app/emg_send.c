/* EMERGENCY page sending pieces, built closed: see emg_send.h.
 *
 * Pure string work, no dependency on the rest of the firmware (not even
 * lib.h), so it compiles and tests on its own and keys nothing. */
#include "emg_send.h"

int emg_send_enabled(void)
{
    return EMG_SEND_ENABLED;
}

/* ---------------------------------------------------------- APRS beacon */

static const char *const prec_word[EMG_PREC_N] = {
    "ROUTINE", "WELFARE", "PRIORITY", "EMERGENCY",
};

const char *emg_prec_word(int prec)
{
    return prec >= 0 && prec < EMG_PREC_N ? prec_word[prec] : "";
}

uint8_t emg_prec_next(uint8_t prec)
{
    return (uint8_t)(prec + 1 >= EMG_PREC_N ? 0 : prec + 1);
}

/* an APRS-safe comment byte: printable ASCII, never '|' or '~' (APRS's own) */
static int aprs_ok(int c)
{
    return c >= 0x20 && c <= 0x7E && c != '|' && c != '~';
}

/* appends to @out, folding every space or non-APRS byte into one space and
 * never leaving a leading or trailing one, up to @max characters */
struct acc {
    char *out;
    int n, max, pending;
};

static void acc_put(struct acc *a, int c)
{
    if (c == ' ' || !aprs_ok(c)) {
        if (a->n > 0)
            a->pending = 1;             /* a gap, only kept if real text follows */
        return;
    }
    if (a->pending && a->n < a->max)
        a->out[a->n++] = ' ';
    a->pending = 0;
    if (a->n < a->max)
        a->out[a->n++] = (char)c;
}

int emg_beacon_comment(int prec, const char *message, char *out, int cap)
{
    struct acc a;
    const char *w;
    int i, max;

    if (prec < 0 || prec >= EMG_PREC_N || cap < 2)
        return -1;
    max = cap - 1;
    if (max > EMG_SEND_COMMENT_MAX)
        max = EMG_SEND_COMMENT_MAX;
    a.out = out;
    a.n = 0;
    a.max = max;
    a.pending = 0;
    w = prec_word[prec];
    for (i = 0; w[i]; i++)
        acc_put(&a, (unsigned char)w[i]);
    if (message) {
        a.pending = a.n > 0;            /* a separating space, only if a message follows */
        for (i = 0; message[i]; i++)
            acc_put(&a, (unsigned char)message[i]);
    }
    out[a.n] = 0;
    return a.n;                         /* >= 1: the word is at least one printable byte */
}

/* ----------------------------------------------------- a form over packet */

int emg_form_lines(const char *data, int len, void (*emit)(void *ctx, const char *line), void *ctx)
{
    char buf[EMG_SEND_LINE + 1];
    int count = 0, pos = 0, last_space = -1, i, c, k;

    if (!data || len < 0)
        return -1;
    for (i = 0; i <= len; i++) {
        int end = i == len;

        c = end ? -1 : (unsigned char)data[i];
        if (!end && c == '\r')
            continue;                   /* CR dropped (CR LF or a bare CR) */
        if (end || c == '\n') {
            if (end && pos == 0)
                break;                  /* a trailing newline makes no extra empty line */
            if (count >= EMG_SEND_LINES_MAX)
                return -1;
            buf[pos] = 0;
            if (emit)
                emit(ctx, buf);
            count++;
            pos = 0;
            last_space = -1;
            continue;
        }
        if (c < 0x20 || c > 0x7E)
            continue;                   /* drop a non-printable byte */
        if (pos >= EMG_SEND_LINE) {     /* wrap before this byte */
            if (last_space > 0) {
                int tail = pos - (last_space + 1);

                if (count >= EMG_SEND_LINES_MAX)
                    return -1;
                buf[last_space] = 0;    /* the space becomes the break */
                if (emit)
                    emit(ctx, buf);
                count++;
                for (k = 0; k < tail; k++)      /* carry the word after the space */
                    buf[k] = buf[last_space + 1 + k];
                pos = tail;
            } else {                    /* a word longer than a line: hard break */
                if (count >= EMG_SEND_LINES_MAX)
                    return -1;
                buf[pos] = 0;
                if (emit)
                    emit(ctx, buf);
                count++;
                pos = 0;
            }
            last_space = -1;
        }
        if (c == ' ')
            last_space = pos;
        buf[pos++] = (char)c;
    }
    return count;
}

int emg_peer_ok(const char *call)
{
    int n = 0, k, ssid;
    const char *s;

    if (!call || !call[0])
        return 0;
    for (; call[n] && call[n] != '-'; n++) {
        char c = call[n];

        if (n >= 6 || !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return 0;
    }
    if (n == 0)
        return 0;
    if (call[n] != '-')
        return call[n] == 0;            /* no SSID */
    s = call + n + 1;
    if (!s[0] || (s[1] && s[2]))        /* one or two digits */
        return 0;
    ssid = 0;
    for (k = 0; s[k]; k++) {
        if (s[k] < '0' || s[k] > '9')
            return 0;
        ssid = ssid * 10 + (s[k] - '0');
    }
    return ssid <= 15 && !(k == 2 && s[0] == '0');
}
