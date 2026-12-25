/* A station in the code plug: its own contact, then its people
 * (stn_card.h). The reader is app/cp_card.c's (docs/CODEPLUG.md, the
 * card file's index: a few 512-byte blocks a look-up, 100,000 people or
 * more). A build without cp_card.c says so instead of guessing: the
 * station page then names the sources it has. */
#include "lib.h"
#include "stn_card.h"

#if defined STN_CODEPLUG || __has_include("cp_card.h")
#include "cp_card.h"

#define CP_DMR 9                        /* shackbox_codeplug.h's modes: chirp's numbers */
#define CP_P25 11
#define CP_NXDN48 13
#define CP_NXDN96 14

static struct stn_from from(int src)
{
    struct stn_from f = { 0, (uint8_t)src, 0 };

    return f;
}

static void person(struct stn_info *i, const struct sbx_cp_person *p)
{
    struct stn_from f = from(STN_S_PEOPLE);
    const uint32_t dmr[2] = { p->dmr1, p->dmr2 };

    stn_set_call(i, p->call);
    stn_name(i, f, p->name);
    stn_place(i, f, p->city, p->state, p->country);
    stn_ids(i, f, dmr, p->n_dmr, p->nxdn, p->p25);
}

/* the operator's own contact of ID @id: 1 found, 0 not, < 0 a fault */
static int contact(void *cp, struct stn_info *i, int mode, uint32_t id)
{
    struct sbx_cp_dest d;
    int r = id ? sbx_cp_dest(cp, (uint8_t)mode, SBX_CP_KIND_PRIVATE, id, &d) : 0;

    if (r > 0) {
        stn_name(i, from(STN_S_CONTACT), d.name);
        stn_set_call(i, d.name);        /* "K1ABC", or "K1ABC Bob": the call, if it is one */
    }
    return r;
}

int stn_cp_look(struct stn_info *i, const struct stn_q *q)
{
    static const uint8_t kinds[] = { [STN_ID_DMR] = SBX_CP_ID_DMR, [STN_ID_NXDN] = SBX_CP_ID_NXDN,
                                     [STN_ID_P25] = SBX_CP_ID_P25 };
    void *cp = cp_card_reader();
    struct sbx_cp_person p;
    int r = 0, c = 0;

    if (!cp)
        return cp_card_state() == CPC_CHECKING ? STN_ST_CHECKING
               : cp_card_state() == CPC_BAD ? STN_ST_BAD : STN_ST_NOFILE;
    if (q->id && q->id_kind > STN_ID_NONE && q->id_kind <= STN_ID_P25)
        r = sbx_cp_person_by_id(cp, kinds[q->id_kind], q->id, &p);
    if (!r && i->call[0]) {
        r = sbx_cp_person_by_call(cp, i->call, &p);
        if (!r && i->portable)
            r = sbx_cp_person_by_call(cp, i->base, &p);
    }
    if (r > 0)
        person(i, &p);
    if (r < 0)
        return STN_ST_BAD;
    /* the contact by its ID, the one it called with or its people entry's */
    if ((c = contact(cp, i, CP_DMR, i->dmr[0])) == 0 && i->dmr[1])
        c = contact(cp, i, CP_DMR, i->dmr[1]);
    if (!c)
        c = contact(cp, i, CP_NXDN96, i->nxdn);
    if (!c)
        c = contact(cp, i, CP_NXDN48, i->nxdn);
    if (!c)
        c = contact(cp, i, CP_P25, i->p25);
    if (c < 0)
        return STN_ST_BAD;
    return r > 0 || c > 0 ? STN_ST_FOUND : STN_ST_MISS;
}

#else

int stn_cp_look(struct stn_info *i, const struct stn_q *q)
{
    (void)i;
    (void)q;
    return STN_ST_NOBUILD;
}

#endif
