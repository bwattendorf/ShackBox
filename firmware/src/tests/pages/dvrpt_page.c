/* app/dv_rpt_ui.c itself, its page never drawn (tests/test_cp_pages.c) */
#include "../../app/dv_rpt_ui.c"

int page_key;                           /* the event's user data (dvmode_page.c too) */
void *lv_event_get_user_data(lv_event_t *e)
{
    (void)e;
    return (void *)(intptr_t)page_key;
}

void dvrpt_page_listen(void)            /* LISTEN INPUT, or BACK TO OUTPUT */
{
    on_listen(0);
}

void dvrpt_page_shift(int k)
{
    page_key = k;
    on_shift(0);
}

void dvrpt_page_close(void)
{
    dv_rpt_ui_closed();
}

int dvrpt_page_listening(void)
{
    return d.listening;
}
