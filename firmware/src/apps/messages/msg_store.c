/* MESSAGES.BIN's card store: see msg_store.h. The remote task owns the
 * card; the gui task leaves a request and reads the result. */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "msg_store.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "msg"

#define MADE_ON 0x5D99                  /* 2026-12-25 in FAT form: no clock in the app */
#define HEAD    256                     /* bytes of a saved file read for its label */

/* the library's field numbers used only for a draft's list label
 * (shackbox_traffic.h; not the FFI, just the numbers) */
#define F_ICS_SUBJECT 5
#define F_ICS_TO_NAME 1
#define F_RG_NUMBER   1

enum { OP_NONE, OP_LIST, OP_SAVE, OP_LOAD, OP_REMOVE };

static struct {
    uint32_t dir;                       /* \SHACKBOX\MESSAGES; 0 if not there */
    int card;

    /* the hand-off (control fields under a critical section) */
    volatile int op;
    volatile unsigned req_seq, done_seq;
    volatile int result;
    char name[13];
    int doclen;
    uint8_t doc[MSG_DOC_MAX];

    /* the snapshot the gui reads after a LIST */
    struct msg_entry entry[MSG_LIST_MAX];
    int n;
    unsigned next_num;
} s;

/* ---- the gui task ---- */

static int issue(int op, const char *name, const uint8_t *doc, int len)
{
    int ok = 0;

    taskENTER_CRITICAL();
    if (s.op == OP_NONE && s.req_seq == s.done_seq) {
        s.op = op;
        if (name)
            format(s.name, sizeof s.name, "%s", name);
        if (doc && len > 0) {
            if (len > MSG_DOC_MAX)
                len = MSG_DOC_MAX;
            memcpy(s.doc, doc, (unsigned)len);
            s.doclen = len;
        }
        s.req_seq++;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

int msg_store_list(void)
{
    return issue(OP_LIST, 0, 0, 0);
}

int msg_store_save(const char *name, const uint8_t *doc, int len)
{
    return issue(OP_SAVE, name, doc, len);
}

int msg_store_load(const char *name)
{
    return issue(OP_LOAD, name, 0, 0);
}

int msg_store_remove(const char *name)
{
    return issue(OP_REMOVE, name, 0, 0);
}

unsigned msg_store_done(void)
{
    unsigned d;

    taskENTER_CRITICAL();
    d = s.done_seq;
    taskEXIT_CRITICAL();
    return d;
}

int msg_store_result(void)
{
    return s.result;
}

int msg_store_busy(void)
{
    int b;

    taskENTER_CRITICAL();
    b = s.req_seq != s.done_seq;
    taskEXIT_CRITICAL();
    return b;
}

int msg_store_card(void)
{
    return s.card && s.dir;
}

int msg_store_count(void)
{
    return s.n;
}

const struct msg_entry *msg_store_entry(int i)
{
    return i >= 0 && i < s.n ? &s.entry[i] : 0;
}

unsigned msg_store_next_num(void)
{
    return s.next_num;
}

const char *msg_store_draft_name(enum msg_kind kind)
{
    return kind == MSG_KIND_ICS ? SDP_MSG_ICS_DRAFT : kind == MSG_KIND_RG ? SDP_MSG_RG_DRAFT : 0;
}

const uint8_t *msg_store_doc(int *len)
{
    if (len)
        *len = s.doclen;
    return s.doc;
}

/* ---- the remote task ---- */

/* the directory walk's finds, gathered without reading files (so fat is
 * not re-entered during fat_dir) */
static struct {
    char name[MSG_LIST_MAX][13];
    int n;
    unsigned maxnum;
    int have_num;
    int ics_draft, rg_draft;
} walk;

static void on_entry(const char *name, uint32_t size, int is_dir, void *ctx)
{
    int num;

    (void)size;
    (void)ctx;
    if (is_dir)
        return;
    if (!strcmp(name, SDP_MSG_ICS_DRAFT)) {
        walk.ics_draft = 1;
        return;
    }
    if (!strcmp(name, SDP_MSG_RG_DRAFT)) {
        walk.rg_draft = 1;
        return;
    }
    num = msg_num_of(name);
    if (num < 0)
        return;
    if (!walk.have_num || (unsigned)num > walk.maxnum) {
        walk.maxnum = (unsigned)num;
        walk.have_num = 1;
    }
    if (walk.n < MSG_LIST_MAX)
        format(walk.name[walk.n++], 13, "%s", name);
}

/* a draft's key field (subject or number) for its list label */
struct draft_label {
    enum msg_kind kind;
    char text[MSG_LABEL_LEN];
    int got;
};

static void draft_field(void *ctx, uint8_t field, const char *val)
{
    struct draft_label *d = ctx;
    uint8_t want = d->kind == MSG_KIND_ICS ? F_ICS_SUBJECT : F_RG_NUMBER;
    uint8_t alt = d->kind == MSG_KIND_ICS ? F_ICS_TO_NAME : F_RG_NUMBER;

    if (d->got == 2)
        return;
    if (field == want) {
        format(d->text, sizeof d->text, "%s", val);
        d->got = 2;
    } else if (field == alt && !d->got) {
        format(d->text, sizeof d->text, "%s", val);
        d->got = 1;
    }
}

/* read a saved file's start, set @e's kind and label */
static void label_saved(struct msg_entry *e)
{
    uint32_t cl, size;
    int r, n;

    e->kind = MSG_KIND_NONE;
    e->label[0] = 0;
    if ((r = fat_find_in(s.dir, e->name, 0, &cl, &size))) {
        format(e->label, sizeof e->label, "(unreadable)");
        return;
    }
    n = size < HEAD ? (int)size : HEAD;
    if (n <= 0 || fat_load(cl, (uint32_t)n, s.doc, MSG_DOC_MAX)) {
        format(e->label, sizeof e->label, "(unreadable)");
        return;
    }
    e->kind = (uint8_t)msg_kind_of((const char *)s.doc, n);
    msg_label((enum msg_kind)e->kind, (const char *)s.doc, n, e->label, sizeof e->label);
}

/* read a draft file, set @e (kind known from its name) and its label */
static void label_draft(struct msg_entry *e, enum msg_kind kind)
{
    struct draft_label d = { .kind = kind };
    uint32_t cl, size;
    enum msg_kind k;
    int n;

    e->kind = (uint8_t)kind;
    e->is_draft = 1;
    e->label[0] = 0;
    if (fat_find_in(s.dir, e->name, 0, &cl, &size))
        return;
    n = size < MSG_DOC_MAX ? (int)size : MSG_DOC_MAX;
    if (n > 0 && !fat_load(cl, (uint32_t)n, s.doc, MSG_DOC_MAX) &&
        !msg_draft_read((const char *)s.doc, n, &k, draft_field, &d))
        format(e->label, sizeof e->label, "%s", d.text);
}

static void do_list(void)
{
    int at = 0;

    walk.n = 0;
    walk.maxnum = 0;
    walk.have_num = walk.ics_draft = walk.rg_draft = 0;
    if (!s.dir) {
        s.n = 0;
        s.next_num = 0;
        s.result = E_NOCARD;
        return;
    }
    fat_dir(s.dir, on_entry, 0);    /* an empty or unreadable folder: nothing to show */
    s.next_num = walk.have_num ? (walk.maxnum >= 99999u ? 99999u : walk.maxnum + 1) : 0;
    if (walk.ics_draft && at < MSG_LIST_MAX) {
        format(s.entry[at].name, 13, "%s", SDP_MSG_ICS_DRAFT);
        label_draft(&s.entry[at++], MSG_KIND_ICS);
    }
    if (walk.rg_draft && at < MSG_LIST_MAX) {
        format(s.entry[at].name, 13, "%s", SDP_MSG_RG_DRAFT);
        label_draft(&s.entry[at++], MSG_KIND_RG);
    }
    for (int i = 0; i < walk.n && at < MSG_LIST_MAX; i++) {
        format(s.entry[at].name, 13, "%s", walk.name[i]);
        s.entry[at].is_draft = 0;
        label_saved(&s.entry[at]);
        at++;
    }
    s.n = at;
    s.result = 0;
}

static void do_save(void)
{
    int r;

    if (!s.dir) {
        s.result = E_NOCARD;
        return;
    }
    r = fat_done(fat_write(s.dir, s.name, s.doc, (uint32_t)s.doclen, MADE_ON, 0));
    if (r)
        LOGW("%s not written: %s", s.name, error_name(r));
    s.result = r;
}

static void do_load(void)
{
    uint32_t cl, size;
    int r, n;

    s.doclen = 0;
    if (!s.dir) {
        s.result = E_NOCARD;
        return;
    }
    if ((r = fat_find_in(s.dir, s.name, 0, &cl, &size))) {
        s.result = r;
        return;
    }
    n = size < MSG_DOC_MAX ? (int)size : MSG_DOC_MAX;
    if (n > 0 && (r = fat_load(cl, (uint32_t)n, s.doc, MSG_DOC_MAX))) {
        s.result = r;
        return;
    }
    s.doclen = n;
    s.result = 0;
}

static void do_remove(void)
{
    int r;

    if (!s.dir) {
        s.result = E_NOCARD;
        return;
    }
    r = fat_done(fat_delete(s.dir, s.name));
    if (r && r != E_NOFILE)
        LOGW("%s not deleted: %s", s.name, error_name(r));
    s.result = r;
}

void msg_store_ready(void)
{
    uint32_t home;
    int r;

    s.card = ic705_dir != 0;
    if (!s.card)
        return;
    if ((r = fat_mkdir(0, SDP_NEW_HOME, MADE_ON, 0, &home)) ||
        (r = fat_mkdir(home, SDP_D_MESSAGES, MADE_ON, 0, &s.dir))) {
        LOGW("%s\\%s not made: %s", SDP_NEW_PATH, SDP_D_MESSAGES, error_name(r));
        s.dir = 0;
        return;
    }
    do_list();
    LOGI("%s\\%s: %d saved, next %05u", SDP_NEW_PATH, SDP_D_MESSAGES, s.n, s.next_num);
}

void msg_store_poll(void)
{
    int op;

    taskENTER_CRITICAL();
    op = s.op;
    taskEXIT_CRITICAL();
    if (op == OP_NONE)
        return;
    switch (op) {
    case OP_LIST: do_list(); break;
    case OP_SAVE: do_save(); break;
    case OP_LOAD: do_load(); break;
    case OP_REMOVE: do_remove(); break;
    default: s.result = E_UNUSABLE; break;
    }
    taskENTER_CRITICAL();
    s.op = OP_NONE;
    s.done_seq = s.req_seq;
    taskEXIT_CRITICAL();
}
