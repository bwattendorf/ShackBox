/* A line of a list on the card changed or added: see csv_edit.h. */
#undef LOG_TAG
#define LOG_TAG "list"
#include "csv_edit.h"
#include "errors.h"
#include "lib.h"
#include "log.h"

#define DATE 0x5B87                     /* 2025-12-07: no clock for the card yet (as memory.c) */

static int edit_gone(uint32_t dir, const char *name)
{
    int r = fat_delete(dir, name);

    return r == E_NOFILE ? 0 : fat_done(r);
}

static int edit_flush(struct csv_edit *e)
{
    int r = e->n ? fat_append(e->dir, e->tmp, e->out, (uint32_t)e->n, DATE, 0) : 0;

    e->n = 0;
    return r;
}

static int edit_put(struct csv_edit *e, char c)
{
    e->out[e->n++] = (uint8_t)c;
    e->last = (uint8_t)c;
    return e->n == (int)sizeof e->out ? edit_flush(e) : 0;
}

static int put_line(struct csv_edit *e, const char *t)
{
    int r = 0;

    while (*t && !r)
        r = edit_put(e, *t++);
    return r ? r : (r = edit_put(e, '\r')) ? r : edit_put(e, '\n');
}

int csv_edit_begin(struct csv_edit *e, uint32_t dir, const char *name, const char *tmp, const char *old,
                   uint32_t target, const char *head, const char *text)
{
    uint32_t cluster;
    int r;

    memset(e, 0, sizeof *e);
    if (strlen(text) > CSV_EDIT_TEXT)
        return E_TOOBIG;
    strcpy(e->text, text);
    e->dir = dir;
    e->name = name;
    e->tmp = tmp;
    e->old = old;
    e->target = target;
    e->line = 1;
    e->last = -1;
    if ((r = edit_gone(dir, tmp)))
        return r;
    r = fat_find_in(dir, name, 0, &cluster, &e->size);
    if (r && r != E_NOFILE)
        return r;
    e->there = !r;
    if (!e->there)
        e->size = 0;
    fat_reader_open(&e->rd, cluster, e->size);
    return !e->size && head ? put_line(e, head) : 0;
}

/* the new file whole under its other name: into the list's place */
static int edit_finish(struct csv_edit *e)
{
    int r;

    if (e->there) {
        if ((r = edit_gone(e->dir, e->old)) || (r = fat_rename(e->dir, e->name, e->old)))
            return r;
    }
    if ((r = fat_rename(e->dir, e->tmp, e->name)) && e->there)
        fat_rename(e->dir, e->old, e->name);    /* not taken: the old list back */
    return r;
}

static int edit_step(struct csv_edit *e, int sectors)
{
    int r;

    for (; sectors > 0 && e->at < e->size; sectors--) {
        uint32_t n = e->size - e->at < 512 ? e->size - e->at : 512;

        if ((r = fat_read_at(&e->rd, e->at, e->in, n)))
            return r;
        for (uint32_t i = 0; i < n; i++) {
            if (e->line != e->target && (r = edit_put(e, (char)e->in[i])))
                return r;
            if (e->in[i] == '\n' && e->line++ == e->target && (r = put_line(e, e->text)))
                return r;
        }
        e->at += n;
    }
    if (e->at < e->size)
        return 1;
    if (e->target && e->line <= e->target) {
        if (e->line != e->target)
            return E_NOFILE;            /* no such line: the file is not the one looked at */
        if ((r = put_line(e, e->text))) /* the last line, without an end */
            return r;
    } else if (!e->target) {
        if (e->last >= 0 && e->last != '\n' && ((r = edit_put(e, '\r')) || (r = edit_put(e, '\n'))))
            return r;
        if ((r = put_line(e, e->text)))
            return r;
    }
    return (r = edit_flush(e)) ? r : edit_finish(e);
}

int csv_edit_step(struct csv_edit *e, int sectors)
{
    int r = edit_step(e, sectors);

    if (r != 1 && r) {
        LOGW("%s: not changed: %s", e->name, error_name(r));
        csv_edit_drop(e);
    }
    return r;
}

void csv_edit_drop(struct csv_edit *e)
{
    uint32_t cluster, size;

    /* not when the list lost its name and did not get it back: then the
     * copy is all there is (csv_edit_recover) */
    if (!e->there || !fat_find_in(e->dir, e->name, 0, &cluster, &size))
        edit_gone(e->dir, e->tmp);
}

void csv_edit_recover(uint32_t dir, const char *name, const char *tmp)
{
    uint32_t cluster, size;

    if (fat_find_in(dir, tmp, 0, &cluster, &size))
        return;
    if (!fat_find_in(dir, name, 0, &cluster, &size)) {
        edit_gone(dir, tmp);
    } else if (size) {
        fat_rename(dir, tmp, name);
        LOGW("%s: taken back from %s", name, tmp);
    }
}
