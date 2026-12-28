/* MENU > DIGITAL > VOICE MEM: see vmem_ui.h. SEND keys only through
 * vmem_send.h (gen_tx), nothing else here transmits. */
#include "FreeRTOS.h"
#include "task.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "theme.h"
#include "tx_guard.h"
#include "vmem.h"
#include "vmem_send.h"
#include "vmem_ui.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    20
#define LIST_Y   24
#define SEL_BG   0x0E6A80               /* the row picked, as MEMORY's */
#define DELETE_MS 3000                  /* DELETE's second touch within this */

static int picked;                      /* kept while the radio is on */

static struct {
    lv_obj_t *root, *info, *row[SBX_VM_SLOTS], *row_l[SBX_VM_SLOTS], *status;
    lv_obj_t *rec_l, *play_l, *del_l, *send_l, *mic_l;
    void (*exit)(void);
    int built, open, dirty;
    int waiting;                        /* the last page's memory not yet back: opened when it is */
    unsigned note_seq;
    uint32_t delete_at;
    struct vmem_status shown;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_rec(lv_event_t *e)
{
    (void)e;
    if (u.open)
        vmem_ask(u.shown.state == VM_REC ? VMW_STOP : VMW_REC, picked);
}

/* MIC: record the radio's microphone (the clips SEND may send) */
static void on_mic(lv_event_t *e)
{
    (void)e;
    if (u.open)
        vmem_ask(u.shown.state == VM_REC ? VMW_STOP : VMW_REC_MIC, picked);
}

static void on_play(lv_event_t *e)
{
    (void)e;
    if (u.open)
        vmem_ask(u.shown.state == VM_PLAY ? VMW_STOP : VMW_PLAY, picked);
}

static void on_delete(lv_event_t *e)
{
    (void)e;
    if (!u.open || !u.shown.ms[picked])
        return;
    if (u.delete_at && now_ms() - u.delete_at < DELETE_MS) {
        u.delete_at = 0;
        vmem_ask(VMW_DELETE, picked);
    } else {
        u.delete_at = now_ms();
        menu_ui_note(tr(STR_VMEM_DELETE_AGAIN));
    }
    u.dirty = 1;
}

/* SEND: the picked memory into the transmitter (vmem_send.h: locked
 * until its bench check, refused while the ARM's transmit audio is
 * compiled off; Transmit OFF and the rest refuse, the note says why);
 * again while it is read or sent: stopped */
static void on_send(lv_event_t *e)
{
    int why;

    (void)e;
    if (!u.open)
        return;
    if (vmem_send_busy()) {
        vmem_send_stop();
        return;
    }
    why = vmem_send_key(picked);
    if (why != TXG_OK)
        menu_ui_note(why == TXG_LOCKED && vmem_send_rx_clip(picked) ? tr(STR_VMEM_SEND_RX_CLIP)
                     : why == TXG_LOCKED && vmem_send_locked() ? tr(STR_VMEM_SEND_BENCH)
                     : why == TXG_LOCKED || why == GEN_TX_BUSY ? tr(STR_VMEM_SEND_BUSY) : gen_tx_why_tr(why));
    u.dirty = 1;
}

static void on_row(lv_event_t *e)
{
    picked = (int)(intptr_t)lv_event_get_user_data(e);
    u.delete_at = 0;
    u.dirty = 1;
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        if (lbl)
            *lbl = l;
    }
    return k;
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void vmem_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int i = 0; i < SBX_VM_SLOTS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_14, UI_FG);
    }
    u.status = ui_text(root, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(u.status, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.status, LIST_W - 8);
    lv_obj_set_pos(u.status, LIST_X + 4, top + LIST_Y + SBX_VM_SLOTS * ROW_H + 4);
    /* five keys, the last one clear of the return key (UI_PAGE_RETURN_Y) */
    key(top + 4, 32, on_rec, tr(STR_VMEM_REC), &u.rec_l);
    key(top + 40, 32, on_play, tr(STR_VMEM_PLAY), &u.play_l);
    key(top + 76, 32, on_delete, tr(STR_VMEM_DELETE), &u.del_l);
    key(top + 112, 32, on_send, tr(STR_VMEM_SEND), &u.send_l);
    key(top + 148, 32, on_mic, tr(STR_VMEM_MIC), &u.mic_l);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    if (picked < 0 || picked >= SBX_VM_SLOTS)
        picked = 0;
    u.waiting = vmem_m != 0;
    u.open = !u.waiting && !vmem_open();
    u.built = 1;
    u.dirty = 1;
    vmem_ui_update();
}

static void time_text(char *t, int size, uint32_t ms)
{
    uint32_t s = (ms + 500) / 1000;

    lv_snprintf(t, size, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void draw(const struct vmem_status *s)
{
    char t[96], a[16], b[16];

    for (int i = 0; i < SBX_VM_SLOTS; i++) {
        if (s->ms[i]) {
            time_text(a, sizeof a, s->ms[i]);
            lv_snprintf(t, sizeof t, "%d   %s   %s  %s", i + 1, a, s->mic[i] ? tr(STR_VMEM_SRC_MIC) : tr(STR_VMEM_SRC_RX),
                        s->what[i]);
        } else {
            lv_snprintf(t, sizeof t, "%d   %s", i + 1, tr(STR_VMEM_EMPTY));
        }
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_text_color(u.row_l[i], ui_c(s->ms[i] ? UI_FG : UI_DIM), 0);
        lv_obj_set_style_bg_opa(u.row[i], i == picked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (!u.open) {
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    } else if (s->state == VM_REC) {
        time_text(a, sizeof a, s->rec_ms);
        lv_snprintf(t, sizeof t, s->rec_mic ? tr(STR_VMEM_RECORDING_MIC) : tr(STR_VMEM_RECORDING), s->slot + 1, a,
                    VMEM_SECONDS);
    } else if (s->state == VM_PLAY) {
        time_text(a, sizeof a, s->play_ms);
        time_text(b, sizeof b, s->play_total_ms);
        lv_snprintf(t, sizeof t, tr(STR_VMEM_PLAYING), s->slot + 1, a, b);
    } else if (s->state == VM_SEND) {
        time_text(a, sizeof a, s->play_ms);
        time_text(b, sizeof b, s->play_total_ms);
        lv_snprintf(t, sizeof t, tr(STR_VMEM_SENDING), s->slot + 1, a, b);
    } else if (s->state == VM_START || s->state == VM_SAVING || s->state == VM_LOADING) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_VMEM_CARD_BUSY));
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_VMEM_IDLE));
    }
    lv_label_set_text(u.info, t);
    lv_obj_set_style_text_color(u.info, ui_c(s->state == VM_REC || s->state == VM_SEND ? UI_RED
                                             : !u.open ? UI_AMBER : UI_FG), 0);
    lv_label_set_text(u.rec_l, s->state == VM_REC && !s->rec_mic ? tr(STR_VMEM_STOP) : tr(STR_VMEM_REC));
    lv_label_set_text(u.mic_l, s->state == VM_REC && s->rec_mic ? tr(STR_VMEM_STOP) : tr(STR_VMEM_MIC));
    lv_label_set_text(u.play_l, s->state == VM_PLAY ? tr(STR_VMEM_STOP) : tr(STR_VMEM_PLAY));
    lv_label_set_text(u.send_l, vmem_send_busy() ? tr(STR_VMEM_STOP) : tr(STR_VMEM_SEND));
    lv_obj_set_style_text_color(u.del_l, ui_c(u.delete_at ? UI_AMBER : UI_FG), 0);
}

void vmem_ui_update(void)
{
    struct vmem_status s;
    int why, busy = vmem_send_busy();

    if (!u.built)
        return;
    why = vmem_send_poll();             /* SEND: started once the clip is ready, over when it is out */
    if (why != TXG_OK && why != VMEM_SEND_UNREADABLE)
        menu_ui_note(why == TXG_LOCKED ? tr(STR_VMEM_SEND_LOCKED)
                     : why == TXG_NO_MODE ? tr(STR_VMEM_SEND_MODE) : gen_tx_why_tr(why));
    if (busy != vmem_send_busy())
        u.dirty = 1;
    if (u.waiting && !vmem_m) {         /* the last page's memory back meanwhile */
        u.waiting = 0;
        u.open = !vmem_open();
        u.dirty = 1;
    }
    if (u.delete_at && now_ms() - u.delete_at >= DELETE_MS) {
        u.delete_at = 0;
        u.dirty = 1;
    }
    vmem_status(&s);
    if (u.open && s.note_seq != u.note_seq) {
        u.note_seq = s.note_seq;
        lv_label_set_text(u.status, s.note);
    }
    if (u.dirty || memcmp(&s, &u.shown, sizeof s)) {
        u.dirty = 0;
        u.shown = s;
        draw(&s);
    }
}

void vmem_ui_dial(int steps)
{
    if (!u.built || !steps)
        return;
    picked += steps;
    picked = picked < 0 ? 0 : picked >= SBX_VM_SLOTS ? SBX_VM_SLOTS - 1 : picked;
    u.delete_at = 0;
    u.dirty = 1;
}

void vmem_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    vmem_send_stop();                   /* nobody left to end it: now */
    if (u.open)
        vmem_close();                   /* stopped; the memory given back by the radio task */
    u.open = 0;
}
