/* app/dr_ui.c itself, its page never drawn: FROM's repeater taken (tests/test_cp_pages.c) */
void vPortFree(void *p);
#include "../../app/dr_ui.c"

void dr_page_use(int sel)               /* 0 DIRECT, 1 RPT.CSV's first */
{
    static uint8_t view[RPT_N];

    d.view = view;
    d.n = 1;
    d.sel = sel;
    use();
}
