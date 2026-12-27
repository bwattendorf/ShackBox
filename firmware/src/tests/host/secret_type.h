/* Typing on ui/secret_kbd.c's keys in a host test, after lv_stub.h: the
 * character's key, on whichever page it is, as the operator finds it */
#ifndef SECRET_TYPE_H
#define SECRET_TYPE_H

static __attribute__((unused)) int secret_type(char c)
{
    const char k[2] = { c, 0 };

    if (c == ' ')
        return stub_touch(tr(STR_ENTRY_SPACE));
    if (stub_touch(k))
        return 1;
    stub_touch(c >= 'A' && c <= 'Z' ? "ABC" : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? "abc" : "!#$");
    return stub_touch(k);
}

#endif
