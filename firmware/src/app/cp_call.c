/* Who is calling, from the code plug: see cp_call.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_call.h"
#include "cp_card.h"
#include "radio.h"

enum { Q_ID = 1, Q_CALL, Q_TG };
enum { S_EMPTY, S_ASKED, S_FOUND, S_NOT };

static struct {
    uint8_t kind;                       /* Q_* */
    uint8_t mode;                       /* RADIO_* (NXDN-N asked as NXDN) */
    volatile uint8_t state;             /* S_* */
    uint32_t id;
    char key[CP_CALL_CALL];             /* Q_CALL: the callsign, upper case, no blanks after */
    TickType_t asked;
    struct cp_who who;                  /* S_FOUND; Q_TG: the name in who.name */
} q[CP_CALL_N];
static int q_next;
static uint32_t q_gen;                  /* cp_card_gen() the answers are of */

/* @mode as the code plug's destinations have it: NXDN-N's are NXDN's */
static int dest_mode(int mode)
{
    return mode == RADIO_NXDN48 ? RADIO_NXDN96 : mode;
}

/* @call as the code plug keeps a callsign: upper case, to its first blank */
static void call_key(const char *call, char key[CP_CALL_CALL])
{
    int n = 0;

    while (call && *call == ' ')
        call++;
    for (; call && *call && *call != ' ' && n < CP_CALL_CALL - 1; call++)
        key[n++] = *call >= 'a' && *call <= 'z' ? (char)(*call - 32) : *call;
    key[n] = 0;
}

/* the question's slot: S_FOUND (and *who), S_ASKED, or S_NOT (not found,
 * or asked longer ago than CP_CALL_WAIT_MS); a new question queued in the
 * oldest slot (S_ASKED) */
static int ask(int kind, int mode, uint32_t id, const char *key, struct cp_who *who)
{
    TickType_t now = xTaskGetTickCount();
    int i, s;

    taskENTER_CRITICAL();
    if (q_gen != cp_card_gen()) {       /* another code plug: nothing it did not say */
        q_gen = cp_card_gen();
        for (i = 0; i < CP_CALL_N; i++)
            q[i].state = S_EMPTY;
    }
    for (i = 0; i < CP_CALL_N; i++)
        if (q[i].state != S_EMPTY && q[i].kind == kind && q[i].mode == mode && q[i].id == id &&
            !strcmp(q[i].key, key))
            break;
    if (i == CP_CALL_N) {
        i = q_next;
        q_next = (q_next + 1) % CP_CALL_N;
        q[i].kind = (uint8_t)kind;
        q[i].mode = (uint8_t)mode;
        q[i].id = id;
        strcpy(q[i].key, key);
        q[i].asked = now;
        q[i].state = S_ASKED;
    }
    s = q[i].state;
    if (s == S_FOUND)
        *who = q[i].who;
    if (s == S_ASKED && now - q[i].asked > pdMS_TO_TICKS(CP_CALL_WAIT_MS))
        s = S_NOT;                      /* given up on: the line goes on without it */
    taskEXIT_CRITICAL();
    return s;
}

int cp_call_get(int mode, uint32_t id, const char *call, struct cp_who *out)
{
    char key[CP_CALL_CALL] = "";
    int s;

    if (cp_card_state() != CPC_READY)
        return CPW_IDS;
    if (!id)
        call_key(call, key);
    if (!id && !key[0])
        return cp_card_count(SBX_CP_S_PEOPLE) ? CPW_NO : CPW_IDS;
    s = ask(id ? Q_ID : Q_CALL, dest_mode(mode), id, key, out);
    if (s == S_FOUND)
        return CPW_YES;
    if (s == S_ASKED)
        return CPW_WAIT;
    return cp_card_count(SBX_CP_S_PEOPLE) ? CPW_NO : CPW_IDS;
}

int cp_call_tg(int mode, uint32_t tg, char name[17])
{
    struct cp_who w;

    if (cp_card_state() != CPC_READY || !tg || ask(Q_TG, dest_mode(mode), tg, "", &w) != S_FOUND)
        return 0;
    memcpy(name, w.name, 16);
    name[16] = 0;
    return 1;
}

/* ---- the remote task */

/* ", " and @b after what @out holds */
static void join(char *out, int size, const char *b)
{
    int n = (int)strlen(out);

    if (b[0] && n < size - 1)
        format(out + n, size - n, "%s%s", n ? ", " : "", b);
}

static void from_person(const struct sbx_cp_person *p, struct cp_who *w)
{
    format(w->name, sizeof w->name, "%s", p->name);
    join(w->place, sizeof w->place, p->city);
    join(w->place, sizeof w->place, p->state);
    join(w->place, sizeof w->place, p->country);
}

/* the answer to a question: 1 and *w, or 0 */
static int look_up(void *r, int kind, int mode, uint32_t id, const char *key, struct cp_who *w)
{
    struct sbx_cp_person p;
    struct sbx_cp_dest d;
    int dest, person;

    memset(w, 0, sizeof *w);
    if (kind == Q_TG) {
        if (sbx_cp_dest(r, (uint8_t)mode, SBX_CP_KIND_GROUP, id, &d) != 1)
            return 0;
        format(w->name, sizeof w->name, "%s", d.name);
        return 1;
    }
    if (kind == Q_ID) {
        uint8_t k = mode == RADIO_DMR ? SBX_CP_ID_DMR : mode == RADIO_P25 ? SBX_CP_ID_P25 : SBX_CP_ID_NXDN;

        /* the code plug's own contact first, then the station */
        dest = sbx_cp_dest(r, (uint8_t)mode, SBX_CP_KIND_PRIVATE, id, &d) == 1;
        person = sbx_cp_person_by_id(r, k, id, &p) == 1;
        if (!dest && !person)
            return 0;
        format(w->call, sizeof w->call, "%s", dest ? d.name : p.call);
        if (person)
            from_person(&p, w);
        return 1;
    }
    /* by callsign: as sent, then without a suffix ("Q1AAA/P", "Q1AAA-7") */
    person = sbx_cp_person_by_call(r, key, &p) == 1;
    if (!person) {
        char base[CP_CALL_CALL];
        int n = 0;

        while (key[n] && key[n] != '/' && key[n] != '-' && n < CP_CALL_CALL - 1) {
            base[n] = key[n];
            n++;
        }
        base[n] = 0;
        person = n && key[n] && sbx_cp_person_by_call(r, base, &p) == 1;
    }
    if (!person)
        return 0;
    format(w->call, sizeof w->call, "%s", p.call);
    from_person(&p, w);
    return 1;
}

void cp_call_poll(void)
{
    for (int i = 0; i < CP_CALL_N; i++) {
        struct cp_who w;
        char key[CP_CALL_CALL];
        uint32_t id;
        int kind, mode, ok;
        void *r;

        taskENTER_CRITICAL();
        kind = q[i].state == S_ASKED ? q[i].kind : 0;
        mode = q[i].mode;
        id = q[i].id;
        strcpy(key, q[i].key);
        taskEXIT_CRITICAL();
        if (!kind)
            continue;
        r = cp_card_reader();
        ok = r && look_up(r, kind, mode, id, key, &w);
        taskENTER_CRITICAL();
        if (q[i].state == S_ASKED && q[i].kind == kind && q[i].id == id && !strcmp(q[i].key, key)) {
            if (ok)
                q[i].who = w;
            q[i].state = ok ? S_FOUND : S_NOT;
        }
        taskEXIT_CRITICAL();
    }
}
