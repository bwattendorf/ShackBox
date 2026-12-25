/* app/dvmem_ui.c itself, its page never drawn: USE (tests/test_cp_pages.c) */
#include "../../app/dvmem_ui.c"

int dvmem_page_done;
static void done(void)
{
    dvmem_page_done++;
}

void dvmem_page_use(int row)            /* RPT.CSV's @row */
{
    static int there;

    d.root = (lv_obj_t *)(void *)&there;
    d.done = done;
    view_n = 2;
    view[0] = 0;
    view[1] = 1;
    sel = row;
    use();
}
