/* hotspot_json.c: the hotspot's state as JSON for its web page: the
 * fields, escaping (quotes, backslashes, control bytes, bytes 0x7F and
 * up), and buffers too small: calls left out whole, never half an object.
 * Each result is read back with lib/json.c. Placeholder calls only. */
#include "host.h"
#include "lib.h"
#include "json.h"
#include "../app/hotspot_json.c"

static struct json pool[200];

static void copy(char *d, const char *s, int size)
{
    int i = 0;

    for (; s[i] && i < size - 1; i++)
        d[i] = s[i];
    d[i] = 0;
}

static void call(struct hs_call *c, const char *my, const char *msg, uint32_t dur_ms, int active)
{
    memset(c, 0, sizeof *c);
    copy(c->my, my, sizeof c->my);
    copy(c->sfx, "TEST", sizeof c->sfx);
    copy(c->ur, "CQCQCQ", sizeof c->ur);
    copy(c->rpt1, "XRF012 C", sizeof c->rpt1);
    copy(c->rpt2, "XRF012 G", sizeof c->rpt2);
    copy(c->msg, msg, sizeof c->msg);
    copy(c->clock, "13:34:56", sizeof c->clock);
    copy(c->utc, "12:34:56", sizeof c->utc);
    c->dur_ms = dur_ms;
    c->active = active;
}

static void status(struct hs_status *s)
{
    memset(s, 0, sizeof *s);
    s->started = 1;
    s->link_on = 1;
    s->link = HS_LINKED;
    copy(s->ref, "XRF012", sizeof s->ref);
    s->mod = 'C';
    s->why = "";
    s->linked_s = 75;
    s->have_last = 1;
    call(&s->last, "W1AW", "ON NOW", 3400, 1);
    s->recent_n = 3;
    call(&s->recent[0], "N0CALL", "FIRST", 12000, 0);
    call(&s->recent[1], "W1AW", "SECOND", 5000, 0);
    call(&s->recent[2], "N0CALL", "", 999, 0);
}

/* @text parsed (a copy): the root, or 0 */
static char parsed[2048];
static const struct json *parse(const char *text)
{
    struct json_error e;

    copy(parsed, text, sizeof parsed);
    return json_parse(parsed, pool, (int)(sizeof pool / sizeof pool[0]), &e);
}

static void fields(void)
{
    struct hs_status s;
    char out[1024];
    const struct json *j, *c, *h;
    int n;

    status(&s);
    n = hs_json(out, sizeof out, &s);
    CHECK(n > 0);
    CHECK_EQ(n, (int)strlen(out));
    j = parse(out);
    CHECK(j != 0);
    CHECK_STR(json_str(json_get(j, "link"), "?"), "linked");
    CHECK_STR(json_str(json_get(j, "ref"), "?"), "XRF012");
    CHECK_STR(json_str(json_get(j, "mod"), "?"), "C");
    CHECK_EQ(json_int(json_get(j, "on"), -1), 1);
    CHECK_STR(json_str(json_get(j, "rf"), "?"), "");
    CHECK_EQ(json_int(json_get(j, "for"), -1), 75);
    CHECK_STR(json_str(json_get(j, "why"), "?"), "");
    c = json_get(j, "cur");
    CHECK(c && c->type == JSON_OBJECT);
    CHECK_STR(json_str(json_get(c, "call"), "?"), "W1AW");
    CHECK_STR(json_str(json_get(c, "sfx"), "?"), "TEST");
    CHECK_STR(json_str(json_get(c, "ur"), "?"), "CQCQCQ");
    CHECK_STR(json_str(json_get(c, "r1"), "?"), "XRF012 C");
    CHECK_STR(json_str(json_get(c, "r2"), "?"), "XRF012 G");
    CHECK_STR(json_str(json_get(c, "utc"), "?"), "12:34:56");
    CHECK_STR(json_str(json_get(c, "src"), "?"), "net");
    CHECK_EQ(json_int(json_get(c, "dur"), -1), 3);
    CHECK_STR(json_str(json_get(c, "msg"), "?"), "ON NOW");
    h = json_get(j, "heard");
    CHECK(h && h->type == JSON_ARRAY);
    CHECK_EQ(json_count(h), 3);
    CHECK_STR(json_str(json_get(h->child, "call"), "?"), "N0CALL");
    CHECK_EQ(json_int(json_get(h->child, "dur"), -1), 12);
    CHECK_STR(json_str(json_get(h->child->next, "msg"), "?"), "SECOND");
    CHECK_EQ(json_int(json_get(h->child->next->next, "dur"), -1), 0);

    /* nothing on now, not linked, a failure said, no calls, no time */
    s.last.active = 0;
    s.link = HS_WAITING;
    s.why = "no answer";
    s.rf_why = "no P25 ID (SET > DV My Station)";
    s.recent_n = 0;
    s.link_on = 0;
    n = hs_json(out, sizeof out, &s);
    CHECK(n > 0);
    j = parse(out);
    CHECK(j != 0);
    CHECK_STR(json_str(json_get(j, "link"), "?"), "waiting to try again");
    CHECK_EQ(json_int(json_get(j, "for"), -1), 0);
    CHECK_EQ(json_int(json_get(j, "on"), -1), 0);
    CHECK_STR(json_str(json_get(j, "why"), "?"), "no answer");
    CHECK_STR(json_str(json_get(j, "rf"), "?"), "no P25 ID (SET > DV My Station)");
    CHECK(json_get(j, "cur") && json_get(j, "cur")->type == JSON_NULL);
    CHECK_EQ(json_count(json_get(j, "heard")), 0);
    s.why = 0;
    s.recent_n = 1;
    s.recent[0].utc[0] = 0;
    CHECK(hs_json(out, sizeof out, &s) > 0);
    j = parse(out);
    CHECK_STR(json_str(json_get(j, "why"), "?"), "");
    CHECK_STR(json_str(json_get(json_get(j, "heard")->child, "utc"), "?"), "--");

    /* every link state has a name */
    for (int l = HS_OFF; l <= HS_WAITING; l++)
        CHECK(!host_same(hs_link_name((enum hs_link)l), "?"));
    CHECK_STR(hs_link_name((enum hs_link)99), "?");
    CHECK_STR(hs_link_name((enum hs_link)-1), "?");
}

static void escaping(void)
{
    struct hs_status s;
    char out[1024], m[21];
    const struct json *j;

    status(&s);
    s.recent_n = 0;
    /* quotes, a backslash, control bytes, DEL and a high byte */
    m[0] = '"';
    m[1] = 'A';
    m[2] = '\\';
    m[3] = '\n';
    m[4] = 1;
    m[5] = 0x1F;
    m[6] = 0x7F;
    m[7] = (char)0xE9;
    m[8] = '"';
    m[9] = '}';
    m[10] = 0;
    copy(s.last.msg, m, sizeof s.last.msg);
    copy(s.last.my, "W1\"AW", sizeof s.last.my);
    CHECK(hs_json(out, sizeof out, &s) > 0);
    {
        const char *want = "\"msg\":\"\\\"A\\\\\\u000a\\u0001\\u001f??\\\"}\"";
        int found = 0;

        for (int i = 0; out[i] && !found; i++) {
            int k = 0;

            while (want[k] && out[i + k] == want[k])
                k++;
            found = !want[k];
        }
        CHECK(found);
    }
    for (int i = 0; out[i]; i++)
        CHECK((unsigned char)out[i] >= 0x20 && (unsigned char)out[i] < 0x7F);
    j = parse(out);
    CHECK(j != 0);
    {
        const char *got = json_str(json_get(json_get(j, "cur"), "msg"), "?");
        char want[12] = { '"', 'A', '\\', '\n', 1, 0x1F, '?', '?', '"', '}', 0 };

        CHECK_STR(got, want);
    }
    CHECK_STR(json_str(json_get(json_get(j, "cur"), "call"), "?"), "W1\"AW");

    /* a field without its NUL (a full array) is read to its size only */
    memset(s.last.ur, 'X', sizeof s.last.ur);
    CHECK(hs_json(out, sizeof out, &s) > 0);
    j = parse(out);
    CHECK_STR(json_str(json_get(json_get(j, "cur"), "ur"), "?"), "XXXXXXXXX");
    s.mod = '"';
    CHECK(hs_json(out, sizeof out, &s) > 0);
    j = parse(out);
    CHECK_STR(json_str(json_get(j, "mod"), "?"), "\"");
}

/* every size from 0 up: either -1 with "" or a whole object, never past
 * the buffer; the calls go whole, the oldest first */
static void too_small(void)
{
    struct hs_status s;
    char out[1100];
    int full, min = -1, seen_cur_null = 0, counts[4] = { 0 };

    status(&s);
    full = hs_json(out, sizeof out, &s);
    CHECK(full > 0);
    for (int size = 0; size <= full + 1; size++) {
        int n;

        memset(out, '#', sizeof out);
        n = hs_json(out, size, &s);
        CHECK(out[size] == '#' || size == (int)sizeof out);  /* nothing written past */
        if (n < 0) {
            CHECK(size == 0 || out[0] == 0);
            CHECK(min < 0);             /* once it fits, it fits at every larger size */
            continue;
        }
        if (min < 0)
            min = size;
        CHECK(n < size);
        CHECK_EQ(n, (int)strlen(out));
        {
            const struct json *j = parse(out), *h, *c;

            CHECK(j != 0);
            if (!j)
                continue;
            CHECK(out[0] == '{' && out[n - 1] == '}');
            h = json_get(j, "heard");
            c = json_get(j, "cur");
            CHECK(h && c);
            if (!h || !c)
                continue;
            if (c->type == JSON_NULL)
                seen_cur_null = 1;
            else
                CHECK_STR(json_str(json_get(c, "call"), "?"), "W1AW");
            if (json_count(h) <= 3)
                counts[json_count(h)]++;
            if (json_count(h) >= 1)     /* the newest kept first */
                CHECK_STR(json_str(json_get(h->child, "msg"), "?"), "FIRST");
            if (size == full + 1)
                CHECK_EQ(json_count(h), 3);
        }
    }
    CHECK(min > 0);
    CHECK(seen_cur_null);
    for (int k = 0; k < 4; k++)
        CHECK(counts[k] > 0);
    CHECK_EQ(hs_json(out, -5, &s), -1);
}

/* Fix 2026-12-23: a YSF room's name (up to 10 letters, ysfnet.h) reaches
 * the screen and the web page whole: the status kept only 6 ("REFLEC"). */
static void room_name(void)
{
    struct hs_status s;
    char out[1024];
    const struct json *j;

    status(&s);
    format(s.ref, sizeof s.ref, "%s", "AMERICALNK");
    CHECK(hs_json(out, sizeof out, &s) > 0);
    j = parse(out);
    CHECK(j != 0);
    CHECK_STR(json_str(json_get(j, "ref"), "?"), "AMERICALNK");
}

int main(void)
{
    fields();
    room_name();
    escaping();
    too_small();
    return check_done("test_hotspot_json");
}
