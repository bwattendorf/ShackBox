/* What LOG SEND's screens share (logsend_ui.c has it): the page they draw
 * on, its keys and lines, and going from one to the next. The gui task. */
#ifndef LOGSEND_IN_H
#define LOGSEND_IN_H

#include <stdint.h>
#include "lang.h"
#include "lvgl.h"


enum {                                  /* the screens (B5.4) */
    SC_LIST,                            /* 0: CERTIFICATES */
    SC_DETAIL,                          /* 0a: one certificate's fields, REMOVE */
    SC_LOAD,                            /* 1: LOAD A CERTIFICATE (where) */
    SC_WEB,                             /* 1a: WAITING FOR THE FILE */
    SC_HELP,                            /* the TQSL steps */
    SC_CARD,                            /* 1b: ON THE CARD, pick a .p12 */
    SC_LOOK,                            /* 2: the file is looked at (cert_file_message) */
    SC_PASS,                            /* 3: the TQSL password (radio-only keyboard) */
    SC_CONFIRM,                         /* 4: is this your certificate? */
    SC_LOCATION,                        /* 5: the station location profile */
    SC_SEAL,                            /* 6: protect it (passphrase / PIN) */
    SC_DONE,                            /* ready; offer to delete the card .p12 */
    SC_WORK,                            /* the worker is at it: reading, or sealing */
    /* the sending (C3; logsend_sendui.c) */
    SC_SEND_FIRST,                      /* what is sent, and to whom: before the first time */
    SC_SEND,                            /* the switches, how many wait, SEND */
    SC_SEND_LIST,                       /* the contacts held, and why */
    SC_SEND_FILES,                      /* the signed files that wait: again, or marked as sent */
    SC_SENDING,                         /* the worker signs, or sends */
    /* the other log services (logsend_svcui.c) */
    SC_SVC,                             /* the five of them, SEND to all that are ON */
    SC_SVC_ONE,                         /* one: its switches, its counts, how the last press ended */
    SC_SVC_LIST,                        /* its contacts held, refused or in doubt */
    SC_SVC_LOGIN                        /* its login typed */
};

#define T(id) tr(STR_LOGSEND_##id)      /* this app's words (ui/lang/en.txt LOGSEND_*) */

#define LS_KEY_X   (LV_HOR_RES - 92)    /* the keys' column at the right */
#define LS_KEY_W   88
#define LS_KEY_H   30
#define LS_KEY_GAP 5
#define LS_LEFT_W  (LS_KEY_X - 10)      /* the text left of it */
#define LS_ALL_W   (LV_HOR_RES - 10)

lv_obj_t *ls_root(void);
int ls_top(void);                       /* the first free line of the page's root */
/* a key with @text, @ud its callback's user data */
lv_obj_t *ls_key(int x, int y, int w, int h, const char *text, lv_event_cb_t cb, void *ud);
/* @t in lines of @w pixels from (@x, @y): the y under its last line */
int ls_para(int x, int y, int w, const lv_font_t *font, uint32_t colour, const char *t);
void ls_title(const char *t, int step); /* "step @step of 6" beside it; 0 none */
void ls_again(void);                    /* the screen drawn again as things are now */
/* why something was not done: amber on the screen that comes next, until
 * the one after it; it stays to be read (a note goes after 1.5 s) */
void ls_why(const char *t);
int ls_why_line(int y, int w);          /* drawn there if there is one: the y under it */

void ls_go(int sc);                     /* to screen @sc */
void ls_return_key(void);               /* the return key, bottom right */
void ls_text(int x, int y, const lv_font_t *f, uint32_t colour, const char *t);
/* a password's keys over the page (ui/secret_kbd.h) */
void ls_ask(const char *title, void (*done)(const char *text));
void ls_ask_most(const char *title, int max, void (*done)(const char *text));  /* @max characters at most */
int ls_work(void (*work)(void));        /* the SEND side's work to the worker: 0, or -1 it is busy (said) */

/* the SEND side (logsend_sendui.c) */
void ls_send_enter(void);               /* the list's SEND key */
void ls_send_build(int sc);
void ls_send_update(int sc);            /* every turn */
void ls_send_over(int dropped);         /* its work is over; @dropped: nobody waits for it */
int ls_send_signing(void);              /* any task: its work now is the signing (the passphrase, the key) */
void ls_send_stop(void);                /* no more; the passphrase and the key gone now, or with the worker */
int ls_send_on(void);                   /* any task: 1 if LoTW's sending is switched ON */
void ls_send_ask_link(void);            /* any task (the console): CHECK LINK, at the screen's next turn */
int ls_send_link_asked(void);           /* the gui task: that was asked: 1 once */
void ls_send_link(void);                /* the gui task: CHECK LINK */
/* for logsend_svcui.c: LOGSEND.CFG as it is, and onto the card; its work to
 * the worker, @look: a look at the log only, for the page that is there: 0, or
 * -1 (said); the operator's touch: a STOP of before is over; the look for
 * LoTW's page again */
struct ls_cfg *ls_send_cfg(void);
void ls_send_cfg_save(void);
int ls_send_rec(void (*work)(void), int look);
void ls_send_begun(void);
void ls_send_look(void);
struct ls_link;
void ls_send_link_text(char *b, int size, const struct ls_link *l);     /* why there was no link, onto @b's text */
#if SIM
void ls_send_demo(int kind);
#endif

/* the other log services (logsend_svcui.c) */
void ls_svc_enter(void);                /* SC_SEND's row */
void ls_svc_build(int sc);
void ls_svc_over(int look, int dropped);        /* its work is over */
int ls_svc_secret(void);                /* any task: a new passphrase typed once is here */
void ls_svc_wipe(void);
#if SIM
void ls_svc_demo(int kind);
#endif

/* FROM THE WEB PAGE (logsend_web.c, wifi/cert_web.h) */
const char *ls_busy_why(void);          /* why nothing starts while the worker is busy: a moment, or for good */
const char *ls_web_why_not(void);       /* why it can not be used now, in words; 0: it can */
int ls_web_changed(void);               /* 1 if that is not what the last ls_web_why_not said */
void ls_web_build(lv_event_cb_t go_on); /* WAITING FOR THE FILE, or that it came: CONTINUE */
int ls_web_update(void);                /* the screen's, every turn: 0 it is over (ls_why has why) */

/* step 5, the station location (logsend_loc.c) */
void ls_loc_start(int32_t dxcc);        /* a certificate of entity @dxcc: LOCS.TXT read, the first guess made */
void ls_loc_build(void (*done)(lv_event_t *e));
int ls_loc_save(char *name, int size);  /* onto the card, and its name for the record: 0, or -1 (said) */
void ls_loc_forget(void);

#endif
