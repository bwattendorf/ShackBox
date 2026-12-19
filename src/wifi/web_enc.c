/* A browser's Accept-Encoding: see web_enc.h */
#include "web_enc.h"

static int end_of_line(char c)
{
    return !c || c == '\r' || c == '\n';
}

static int space(char c)
{
    return c == ' ' || c == '\t';
}

/* [s, e) is @name, case ignored */
static int named(const char *s, const char *e, const char *name)
{
    for (; s < e && *name; s++, name++) {
        char a = *s;

        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (a != *name)
            return 0;
    }
    return s == e && !*name;
}

/* the parameters [p, e) after a coding's name say q=0 (0, 0., 0.0 ...) */
static int q_zero(const char *p, const char *e)
{
    while (p < e) {
        while (p < e && *p != ';')
            p++;
        if (p == e)
            return 0;
        for (p++; p < e && space(*p); p++)
            ;
        if (p < e && (*p == 'q' || *p == 'Q')) {
            const char *v = p + 1;

            while (v < e && space(*v))
                v++;
            if (v < e && *v == '=') {
                for (v++; v < e && space(*v); v++)
                    ;
                if (v == e || *v != '0')
                    return 0;
                if (++v < e && *v == '.')
                    for (v++; v < e && *v == '0'; v++)
                        ;
                return v == e || space(*v) || *v == ';';
            }
        }
    }
    return 0;
}

int web_takes_gzip(const char *v)
{
    int gz = -1, any = -1;              /* -1 not named; 0 refused; 1 taken */

    if (!v)
        return 0;
    while (!end_of_line(*v)) {
        const char *s = v, *e, *ne;

        while (!end_of_line(*v) && *v != ',')
            v++;
        e = v;
        if (*v == ',')
            v++;
        while (s < e && space(*s))
            s++;
        for (ne = s; ne < e && *ne != ';' && !space(*ne); ne++)
            ;
        if (named(s, ne, "gzip") || named(s, ne, "x-gzip"))
            gz = !q_zero(ne, e);
        else if (named(s, ne, "*"))
            any = !q_zero(ne, e);
    }
    return gz >= 0 ? gz : any == 1;
}
