/* app/dv_rpt_ui.c itself, its page never drawn (tests/test_cp_pages.c) */
#include "../../app/dv_rpt_ui.c"

static int data;
void *lv_event_get_user_data(lv_event_t *e)
{
    (void)e;
    return (void *)(intptr_t)data;
}

void dvrpt_page_listen(void)            /* LISTEN INPUT, or BACK TO OUTPUT */
{
    on_listen(0);
}

void dvrpt_page_shift(int k)
{
    data = k;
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
