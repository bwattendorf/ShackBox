/* The GatewayStatus request and its answer's reader: see wl_http.h */
#include "lib.h"
#include "wl_cfg.h"
#include "wl_http.h"

/* @s form-encoded onto @out at *@n (@cap): 0, or -1 too small */
static int put_form(char *out, int cap, int *n, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";

    for (; *s; s++) {
        char c = *s;
        int keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                   c == '-' || c == '_' || c == '.' || c == '~';

        if (*n + (keep ? 1 : 3) >= cap)
            return -1;
        if (keep) {
            out[(*n)++] = c;
        } else {
            out[(*n)++] = '%';
            out[(*n)++] = hex[(uint8_t)c >> 4];
            out[(*n)++] = hex[(uint8_t)c & 15];
        }
    }
    return 0;
}

int wl_http_status_request(char *out, int cap, const char *key)
{
    char form[WL_KEY_MAX * 3 + 80];
    int f = 0, n;

    if (wl_key_ok(key))
        return -1;
    memcpy(form, "key=", 4);
    f = 4;
    if (put_form(form, (int)sizeof form, &f, key))
        return -1;
    n = format(form + f, (int)sizeof form - f, "%s", "&Mode=AnyAll&HistoryHours=48&ServiceCodes=PUBLIC");
    if (f + n >= (int)sizeof form)
        return -1;
    f += n;
    n = format(out, cap,
               "POST " WL_API_PATH " HTTP/1.0\r\n"
               "Host: " WL_API_HOST "\r\n"
               "User-Agent: ShackBox\r\n"
               "Accept: application/json\r\n"
               "Accept-Encoding: identity\r\n"
               "Connection: close\r\n"
               "Content-Type: application/x-www-form-urlencoded\r\n"
               "Content-Length: %d\r\n\r\n%s",
               f, form);
    memset(form, 0, sizeof form);       /* the key not left on the stack */
    return n < cap ? n : -1;
}

void wl_http_begin(struct wl_http *h)
{
    memset(h, 0, sizeof *h);
    h->length = -1;
}

static char low(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* the header line's name is @name (any case): its value, or 0 */
static const char *value_of(const char *line, const char *name)
{
    int i = 0;

    for (; name[i]; i++)
        if (low(line[i]) != name[i])
            return 0;
    if (line[i] != ':')
        return 0;
    for (i++; line[i] == ' ' || line[i] == '\t'; i++)
        ;
    return line + i;
}

static int has_word(const char *v, const char *w)
{
    int n = (int)strlen(w);

    for (; *v; v++) {
        int i = 0;

        while (i < n && low(v[i]) == w[i])
            i++;
        if (i == n)
            return 1;
    }
    return 0;
}

static void fail(struct wl_http *h, int e)
{
    h->state = WLH_ERROR;
    h->error = e;
}

/* a whole header line (CR and LF gone) */
static void head_line(struct wl_http *h)
{
    const char *v;

    if (!h->status) {
        /* "HTTP/1.x 200 OK" */
        int i = 0, code = 0;

        if (strncmp(h->line, "HTTP/", 5)) {
            fail(h, WLH_E_STATUS);
            return;
        }
        while (h->line[i] && h->line[i] != ' ')
            i++;
        while (h->line[i] == ' ')
            i++;
        for (int k = 0; k < 3; k++, i++) {
            if (h->line[i] < '0' || h->line[i] > '9') {
                fail(h, WLH_E_STATUS);
                return;
            }
            code = code * 10 + h->line[i] - '0';
        }
        h->status = code;
        return;
    }
    if (!h->line[0]) {                  /* the blank line: the body next */
        if (h->status != 200) {
            fail(h, WLH_E_STATUS);
            return;
        }
        if (h->gzip) {
            fail(h, WLH_E_ENCODING);
            return;
        }
        h->state = h->length == 0 ? WLH_DONE : WLH_BODY;
        return;
    }
    if ((v = value_of(h->line, "content-length"))) {
        int32_t len = 0;

        if (*v < '0' || *v > '9') {
            fail(h, WLH_E_HEADER);
            return;
        }
        for (; *v >= '0' && *v <= '9'; v++) {
            if (len > 200000000) {
                fail(h, WLH_E_HEADER);
                return;
            }
            len = len * 10 + (*v - '0');
        }
        h->length = len;
    } else if ((v = value_of(h->line, "transfer-encoding"))) {
        if (has_word(v, "chunked"))
            h->chunked = 1;
    } else if ((v = value_of(h->line, "content-encoding"))) {
        if (!has_word(v, "identity"))
            h->gzip = 1;
    }
}

/* chunked bodies: the size line in hex, CRLF, the data, CRLF */
enum { CH_SIZE, CH_EXT, CH_SIZE_LF, CH_DATA, CH_DATA_CR, CH_DATA_LF, CH_TRAILER };

static int hexval(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                                                                       : -1;
}

int wl_http_feed(struct wl_http *h, const uint8_t *data, int n,
                 void (*body)(void *ctx, const uint8_t *d, int n), void *ctx)
{
    int i = 0;

    while (i < n && h->state != WLH_ERROR && h->state != WLH_DONE) {
        if (h->state == WLH_HEAD) {
            char c = (char)data[i++];

            if (c == '\n') {
                if (h->line_n && h->line[h->line_n - 1] == '\r')
                    h->line_n--;
                h->line[h->line_n] = 0;
                head_line(h);
                h->line_n = 0;
            } else if (h->line_n < (int)sizeof h->line - 1) {
                h->line[h->line_n++] = c;
            }
            continue;
        }
        if (!h->chunked) {
            int k = n - i;

            if (h->length >= 0 && (uint32_t)k > (uint32_t)h->length - h->body)
                k = (int)((uint32_t)h->length - h->body);
            if (k > 0)
                body(ctx, data + i, k);
            h->body += (uint32_t)k;
            i += k;
            if (h->length >= 0 && h->body >= (uint32_t)h->length)
                h->state = WLH_DONE;
            continue;
        }
        switch (h->chunk_state) {
        case CH_SIZE: {
            char c = (char)data[i++];
            int x = hexval(c);

            if (x >= 0) {
                if (h->chunk_left > 0x0FFFFFFu) {
                    fail(h, WLH_E_CHUNK);
                    break;
                }
                h->chunk_left = h->chunk_left * 16 + (uint32_t)x;
            } else if (c == ';' || c == ' ') {
                h->chunk_state = CH_EXT;
            } else if (c == '\r') {
                h->chunk_state = CH_SIZE_LF;
            } else {
                fail(h, WLH_E_CHUNK);
            }
            break;
        }
        case CH_EXT:
            if (data[i++] == '\r')
                h->chunk_state = CH_SIZE_LF;
            break;
        case CH_SIZE_LF:
            if (data[i++] != '\n') {
                fail(h, WLH_E_CHUNK);
                break;
            }
            h->chunk_state = h->chunk_left ? CH_DATA : CH_TRAILER;
            h->line_n = 0;
            break;
        case CH_DATA: {
            int k = n - i;

            if ((uint32_t)k > h->chunk_left)
                k = (int)h->chunk_left;
            body(ctx, data + i, k);
            h->body += (uint32_t)k;
            h->chunk_left -= (uint32_t)k;
            i += k;
            if (!h->chunk_left)
                h->chunk_state = CH_DATA_CR;
            break;
        }
        case CH_DATA_CR:
            if (data[i++] != '\r')
                fail(h, WLH_E_CHUNK);
            else
                h->chunk_state = CH_DATA_LF;
            break;
        case CH_DATA_LF:
            if (data[i++] != '\n')
                fail(h, WLH_E_CHUNK);
            else
                h->chunk_state = CH_SIZE;
            break;
        case CH_TRAILER: {                  /* lines until a blank one */
            char c = (char)data[i++];

            if (c == '\n') {
                if (h->line_n == 0)
                    h->state = WLH_DONE;
                h->line_n = 0;
            } else if (c != '\r') {
                h->line_n++;
            }
            break;
        }
        }
    }
    return h->state;
}

int wl_http_end(const struct wl_http *h)
{
    if (h->state == WLH_ERROR || h->status != 200)
        return -1;
    if (h->state == WLH_DONE)
        return 0;
    if (h->state == WLH_BODY && !h->chunked && h->length < 0)
        return 0;                       /* HTTP/1.0: the end is the close */
    return -1;
}
