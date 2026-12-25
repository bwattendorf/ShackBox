/* The shared macro keys' note (app/macro_ui.c), which ShackBox shows over
 * its menu, over the kit's page */
#include "kit_page.h"
#include "menu_ui.h"

void menu_ui_note(const char *text)
{
    kit_note(text);
}
