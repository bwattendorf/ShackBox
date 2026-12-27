/* LOG SEND: FROM THE WEB PAGE (B5.4 screen 1a). The words and the waiting;
 * the page itself is wifi/cert_web.c's. Nothing goes further by itself: the
 * operator sees who sent a file and touches CONTINUE. The gui task. */
#include "cert_web.h"
#include "logsend_in.h"
#include "theme.h"

static enum cert_web_why said;          /* ls_web_why_not's last */
static int came, up;                    /* as drawn */
static lv_obj_t *secs_line;             /* only while waiting; the screen's */

const char *ls_web_why_not(void)
{
    switch (said = cert_web_why()) {
    case CERT_WEB_READY:      return 0;
    case CERT_WEB_WLAN_OFF:   return T(WEB_NOT_WLAN);
    case CERT_WEB_NOT_JOINED: return T(WEB_NOT_JOINED);
    case CERT_WEB_ABSENT:     return T(WEB_NOT_HERE);
    case CERT_WEB_OPEN_NET:   return T(WEB_NOT_OPEN);
    default:                  return T(WEB_NOT_PASS);
    }
}

int ls_web_changed(void)
{
    return cert_web_why() != said;
}

static void time_left(void)
{
    char b[LANG_LINE_MAX + 16];

    lv_snprintf(b, sizeof b, T(WEB_LEFT), (unsigned long)cert_web_secs());
    lv_label_set_text(secs_line, b);
}

#define IP(a) (unsigned long)((a) >> 24 & 255), (unsigned long)((a) >> 16 & 255), \
              (unsigned long)((a) >> 8 & 255), (unsigned long)((a) & 255)

void ls_web_build(lv_event_cb_t go_on)
{
    uint32_t n = 0, ip = 0;
    char b[LANG_LINE_MAX + 64];
    int y = ls_top() + 28;

    secs_line = 0;
    came = cert_web_held(&n, &ip);
    up = cert_web_up();
    ls_title(came ? T(WEB_CAME) : T(WEB_TITLE), came ? 0 : 1);
    y = ls_why_line(y, LS_ALL_W);
    if (came) {
        lv_snprintf(b, sizeof b, T(WEB_CAME_FROM), (unsigned long)n, IP(ip));
        y = ls_para(4, y, LS_ALL_W, &ui_font_semi_14, UI_FG, b);
        y = ls_para(4, y + 4, LS_ALL_W, &ui_font_semi_12, UI_AMBER, T(WEB_CAME_HOW));
        ls_key(4, y + 6, 160, LS_KEY_H, T(KEY_CONTINUE), go_on, 0);
        return;
    }
    if (up) {
        ip = cert_web_ip();
        lv_snprintf(b, sizeof b, "http://%lu.%lu.%lu.%lu/cert", IP(ip));
    }
    y = ls_para(4, y, LS_ALL_W, &ui_font_bold_18, UI_AMBER, up ? b : T(WEB_STARTING));
    y = ls_para(4, y + 4, LS_ALL_W, &ui_font_semi_12, UI_FG, T(WEB_HOW));
    y = ls_para(4, y + 4, LS_ALL_W, &ui_font_semi_12, UI_FG, T(WEB_NO_PASS));
    secs_line = ui_text(ls_root(), &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(secs_line, 4, y + 6);
    time_left();
}

int ls_web_update(void)
{
    if (came)
        return 1;                       /* it stays until touched, or five minutes (watch) */
    if (cert_web_held(0, 0) || cert_web_up() != up) {
        ls_again();
        return 1;
    }
    if (ls_web_why_not()) {             /* the network went */
        ls_why(ls_web_why_not());
        return 0;
    }
    if (!cert_web_secs()) {
        ls_why(T(WHY_WEB_LATE));
        return 0;
    }
    if (secs_line)
        time_left();
    return 1;
}
