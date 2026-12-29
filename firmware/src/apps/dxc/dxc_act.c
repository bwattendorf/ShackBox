/* Parks on the DX CLUSTER page, and SPOT ME's line: see dxc_act.h */
#include "dxc_act.h"
#include "lib.h"

static int in_word(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '/';
}

int dxc_act_find(const char *c, char ref[POTA_REF_MAX + 1])
{
    ref[0] = 0;
    while (c && *c) {
        char w[POTA_REF_MAX + 1];
        int n = 0, prog;

        while (*c && !in_word(*c))
            c++;
        while (in_word(*c)) {
            if (n <= POTA_REF_MAX)
                n++;
            if (n <= POTA_REF_MAX)
                w[n - 1] = *c;
            c++;
        }
        if (!n || n > POTA_REF_MAX)
            continue;
        w[n] = 0;
        if ((prog = pota_ref_prog(w)) != POTA_PROG_NONE) {
            pota_ref_valid(prog, w, ref);       /* in capitals */
            return prog;
        }
    }
    return POTA_PROG_NONE;
}

/* capital letters, digits, and "/" when @slash: 1..@max of them */
static int plain(const char *s, int max, int slash)
{
    int n = 0;

    for (; s && s[n]; n++)
        if (n >= max || !((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= '0' && s[n] <= '9') || (slash && s[n] == '/')))
            return 0;
    return n > 0;
}

int dxc_act_line(char *out, int size, uint32_t hz, const char *call, const char *mode, int prog, const char *ref)
{
    char r[POTA_REF_MAX + 1];
    int n;

    if (size < 1)
        return -1;
    out[0] = 0;
    if (!plain(call, POTA_CALL_MAX, 1) || !plain(mode, POTA_MODE_MAX, 0) || !pota_ref_valid(prog, ref, r) ||
        !pota_band(hz)[0])
        return -1;
    n = format(out, size, "DX %u.%u %s %s %s %s", (unsigned)(hz / 1000), (unsigned)(hz % 1000 / 100), call, mode,
               pota_prog_name(prog), r);
    if (n > 0 && n < size)
        return n;
    out[0] = 0;
    return -1;
}
