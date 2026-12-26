/* The state and the entity a list takes from the operator's saved online
 * records for its needed marks (app/needed_who.c): only what is sure. */
#include <string.h>
#include "host.h"
#include "rtos.h"

static struct { char call[16]; const char *state, *grid; int dxcc, src, whole; } rec;
static int asked;
#include "../app/stn_card.h"
int stn_ask(const struct stn_q *q, int logs, struct stn_info *out)
{
    asked++;
    CHECK_EQ(logs, STN_ASK_LIST);
    memset(out, 0, sizeof *out);
    if (strcmp(q->call, rec.call))
        return 1;
    if (!rec.whole)
        return 0;
    strcpy(out->state, rec.state);
    out->place_from.src = (uint8_t)rec.src;
    out->dxcc = (uint16_t)rec.dxcc;
    if (rec.grid) {
        strcpy(out->grid, rec.grid);
        out->has_pos = 1;
        out->pos_from.src = STN_S_ONLINE;
    }
    return 1;
}
static int indexed = 1;
static uint32_t mask = 0xFFFFFFFFu;
int needed_is_indexed(void) { return indexed; }
uint32_t needed_awards_mask(void) { return mask; }

#include "../app/needed_who.c"

static struct needed_extra x;
static char st[3];
static const char *who(const char *call, const char *grid)
{
    memset(&x, 0, sizeof x);
    x.grid = grid;
    needed_who(&x, call, st);
    CHECK(!x.state == !st[0]);
    CHECK(!x.state || x.state_sure);
    return x.state ? x.state : "";
}

static void set(const char *call, const char *state, const char *grid, int dxcc, int src)
{
    strcpy(rec.call, call);
    rec.state = state;
    rec.grid = grid;
    rec.dxcc = dxcc;
    rec.src = src;
    rec.whole = 1;
}

int main(void)
{
    set("W1ABC", "CT", "FN31pr", 291, STN_S_ONLINE);
    CHECK_STR(who("W1ABC", 0), "CT");
    CHECK_EQ(x.dxcc, 0);                /* the call says it itself */
    CHECK_STR(who("W1ABC", "FN31"), "CT");
    CHECK_STR(who("W1ABC", "EL98"), "");        /* on holiday */
    CHECK_STR(who("W1XYZ", 0), "");     /* no record */
    asked = 0;
    CHECK_STR(who("W1ABC/4", 0), "");   /* the record is the home station's */
    CHECK_STR(who("DL1ABC", 0), "");
    CHECK_STR(who("", 0), "");
    CHECK_STR(who("3112345", 0), "");
    CHECK_EQ(asked, 0);                 /* nothing to win: the card is left alone */
    mask = 1;                           /* no WAS award on */
    CHECK_STR(who("W1ABC", 0), "");
    CHECK_EQ(asked, 0);
    mask = 0xFFFFFFFFu;
    indexed = 0;
    CHECK_STR(who("W1ABC", 0), "");
    CHECK_EQ(asked, 0);
    indexed = 1;
    set("W1ABC", "CT", 0, 291, STN_S_PEOPLE);   /* a radio ID's address is not the operator's look-up */
    CHECK_STR(who("W1ABC", 0), "");
    set("W1ABC", "Connecticut", 0, 291, STN_S_ONLINE);
    CHECK_STR(who("W1ABC", 0), "");
    /* a call that does not tell its entity surely: the record does */
    set("KH6ABC", "OH", 0, 291, STN_S_ONLINE);
    CHECK_STR(who("KH6ABC", 0), "OH");
    CHECK_EQ(x.dxcc, 291);
    set("KH6ABC", "OH", 0, 0, STN_S_ONLINE);
    CHECK_STR(who("KH6ABC", 0), "");
    CHECK_EQ(x.dxcc, 0);
    /* not there yet: asked again once, a little later */
    CHECK(!needed_who_due());
    rec.whole = 0;
    CHECK_STR(who("KH6ABC", 0), "");
    CHECK(!needed_who_due());
    host_rtos_ticks += 600;
    CHECK(needed_who_due());
    CHECK(!needed_who_due());
    return check_done("test_needed_who");
}
