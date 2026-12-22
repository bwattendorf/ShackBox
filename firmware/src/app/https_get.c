/* The shared text of an HTTPS GET: see https_get.h. No socket, no TLS. */
#include "https_get.h"
#include "http_req.h"                   /* http_req_status: the same status line */
#include "lib.h"

static int hg_clean(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7F)
            return 0;                   /* nothing that could end a header early */
    return 1;
}

int https_get_build(char *out, int size, const char *host, uint16_t port, const char *path, const char *user_agent,
                    const char *accept)
{
    char at[8] = "";
    int n;

    if (!out || size <= 0 || !host || !path || !user_agent)
        return -1;
    if (!hg_clean(host) || !hg_clean(path) || !hg_clean(user_agent) || (accept && !hg_clean(accept)))
        return -1;
    if (port != 443)
        format(at, sizeof at, ":%u", (unsigned)port);
    n = format(out, size, "GET %s%s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: %s\r\n", *path == '/' || *path == '?' ? "" : "/",
               path, host, at, user_agent);
    if (n >= size)
        return -1;
    if (accept && accept[0]) {
        n += format(out + n, size - n, "Accept: %s\r\n", accept);
        if (n >= size)
            return -1;
    }
    n += format(out + n, size - n, "Connection: close\r\n\r\n");
    return n < size ? n : -1;
}

int https_get_status(const char *in, int n)
{
    return http_req_status(in, n);
}

int https_get_body_offset(const char *in, int n)
{
    int i;

    if (!in || n < 4)
        return -1;
    for (i = 0; i + 3 < n; i++)
        if (in[i] == '\r' && in[i + 1] == '\n' && in[i + 2] == '\r' && in[i + 3] == '\n')
            return i + 4;
    return -1;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* the start of the field value after a "name:" at the start of a header
 * line in [p, end), case-insensitive; 0 if not found */
static const char *find_header(const char *p, const char *end, const char *name)
{
    int at_line_start = 1;

    while (p < end) {
        if (at_line_start) {
            const char *q = p;
            const char *nm = name;

            while (q < end && *nm && lower((unsigned char)*q) == lower((unsigned char)*nm)) {
                q++;
                nm++;
            }
            if (!*nm && q < end && *q == ':')
                return q + 1;           /* just past the colon */
        }
        at_line_start = (*p == '\n');
        p++;
    }
    return 0;
}

int32_t https_get_content_length(const char *in, int header_len, int32_t max)
{
    const char *v, *end;
    int64_t val = 0;
    int any = 0;

    if (!in || header_len <= 0 || max < 0)
        return -1;
    end = in + header_len;
    v = find_header(in, end, "Content-Length");
    if (!v)
        return -1;
    while (v < end && (*v == ' ' || *v == '\t'))
        v++;
    while (v < end && *v >= '0' && *v <= '9') {
        val = val * 10 + (*v - '0');
        if (val > max)
            val = max;                  /* clamp, do not overflow */
        v++;
        any = 1;
    }
    return any ? (int32_t)val : -1;
}
