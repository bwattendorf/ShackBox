/* The EXIT key in a card app that draws its own screen (apps/kit/kit_keys.h):
 * it leaves an app that has no use for it; one that took it is left alone. */
#include "host.h"
#include "kit_keys.h"

int main(void)
{
    struct input_event e = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };

    CHECK(kit_key_leaves(&e, 0));       /* not taken, or no input function: out */
    CHECK(!kit_key_leaves(&e, 1));      /* the app closed a view of its own with it */
    e.value = 0;
    CHECK(!kit_key_leaves(&e, 0));      /* the key let go: not a second time */
    e.value = 1;
    e.id = KEY_MENU;
    CHECK(!kit_key_leaves(&e, 0));
    e.type = INPUT_DIAL;
    e.id = KEY_EXIT;                    /* a dial with the same number */
    CHECK(!kit_key_leaves(&e, 0));
    e.type = INPUT_TOUCH;
    CHECK(!kit_key_leaves(&e, 0));
    return check_done("test_kit_keys");
}
