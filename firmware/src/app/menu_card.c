/* The operator's own MENU on the card: see menu_card.h */
#undef LOG_TAG
#define LOG_TAG "menu"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "menu_card.h"

#define DATE 0x5D9C                     /* 2026-12-28: no clock here (as theme_card.c's) */
#define BARRIER() __asm__ volatile("" ::: "memory")

_Static_assert(ML_TEXT_MAX % 512 == 0, "fat_load reads whole sectors");

static struct menu_lay *volatile staged;        /* read, for the GUI task */
static char *volatile save_text;                /* to be written; 0 nothing asked */
static int save_len;
static volatile int said;

struct menu_lay *menu_card_take(void)
{
    struct menu_lay *l = staged;

    if (l) {
        BARRIER();
        staged = 0;
    }
    return l;
}

int menu_card_save(const struct menu_lay *l)
{
    char *t;
    int n;

    if (save_text)
        return 0;
    if (!heap_room(ML_TEXT_MAX) || !(t = pvPortMalloc(ML_TEXT_MAX)))
        return -1;
    if ((n = ml_write(l, t, ML_TEXT_MAX)) < 0) {
        vPortFree(t);
        return -1;
    }
    save_len = n;
    BARRIER();
    save_text = t;
    return 1;
}

int menu_card_said(void)
{
    int s = said;

    if (s)
        said = 0;
    return s;
}

/* ------------------------------------------------------------ the remote task */

void menu_card_start(void)
{
    struct menu_lay *l;
    uint32_t dir, cluster, size;
    char *t;
    int r;

    if ((!ic705_dir && card_open()) || sdp_file_dir(SDF_MENU, &dir) ||
        fat_find_in(dir, MENU_FILE, 0, &cluster, &size))
        return;                         /* none: the built-in menu */
    if (!size || size > ML_TEXT_MAX) {
        LOGW("%s: %lu bytes: not used", MENU_FILE, (unsigned long)size);
        return;
    }
    if (!heap_room(ML_TEXT_MAX + sizeof *l) || !(t = pvPortMalloc(ML_TEXT_MAX)))
        return;
    l = pvPortMalloc(sizeof *l);
    r = !l ? E_NOMEM : fat_load(cluster, size, (uint8_t *)t, ML_TEXT_MAX);
    if (r) {
        LOGW("%s: %s", MENU_FILE, error_name(r));
    } else if ((r = ml_parse(t, (int)size, l))) {
        LOGW("%s: %s: the built-in menu", MENU_FILE, r == ML_E_SET ? "no SET on MENU"
             : r == ML_E_OLD ? "made for the menu before the folders (EDIT makes a new one)" : "not a menu");
    } else if (!ml_is_default(l)) {
        LOGI("%s: your own menu", MENU_FILE);
        BARRIER();
        staged = l;
        l = 0;
    }
    vPortFree(t);
    if (l)
        vPortFree(l);
}

/* the new text whole under another name first: a power cut leaves the old
 * menu, the new one, or none (the built-in menu), never half of one */
static int save(void)
{
    uint32_t dir;
    int r;

    if ((!ic705_dir && card_open()) || sdp_file_dir(SDF_MENU, &dir))
        return E_NOCARD;
    r = fat_done(fat_write(dir, MENU_TMP, (const uint8_t *)save_text, (uint32_t)save_len, DATE, 0));
    if (!r) {
        r = fat_delete(dir, MENU_FILE);
        r = r == E_NOFILE ? 0 : fat_done(r);
        r = r ? r : fat_done(fat_rename(dir, MENU_TMP, MENU_FILE));
    }
    return r;
}

void menu_card_poll(void)
{
    char *t = save_text;
    int r;

    if (!t)
        return;
    r = save();
    if (r)
        LOGW("%s: not written: %s", MENU_FILE, error_name(r));
    else
        LOGI("%s written", MENU_FILE);
    vPortFree(t);
    said = r ? -1 : 1;
    BARRIER();
    save_text = 0;
}
