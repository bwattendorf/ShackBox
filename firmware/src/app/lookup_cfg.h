/* LOOKUP.TXT's logins (lookup_cfg.c). Pure: no card, no RTOS. */
#ifndef LOOKUP_CFG_H
#define LOOKUP_CFG_H

#define LOOKUP_CFG_FILE_MAX 1024        /* bytes; a longer file is not read */
#define LOOKUP_USER_MAX 32
#define LOOKUP_PASS_MAX 64
#define LOOKUP_LOGINS 2                 /* SBX_LOOKUP_QRZ, SBX_LOOKUP_HAMQTH */

struct lookup_login {
    char user[LOOKUP_USER_MAX + 1], pass[LOOKUP_PASS_MAX + 1];
};

/* @service's login in @text (@n bytes): 1, or 0 none (@out all 0): no line of
 * it, an empty one, one too long or with a control character. KEY=value a
 * line, the key in any case; blanks around the key and the user name and a
 * CR at the end go, a blank in a password stays. The last line of a key
 * counts. */
int lookup_cfg_login(const char *text, int n, int service, struct lookup_login *out);

/* which of them @text has: a bit each, the user name of @service at
 * 2 * service, its password at the next */
int lookup_cfg_have(const char *text, int n);

/* @text (@n bytes, room for @room) with @service's user name (@pass 0) or
 * password (1) now @value: every other line stays, its own go. The new
 * length, or -1: no value that lookup_cfg_login would take, or no room; the
 * text is then as it was */
int lookup_cfg_put(char *text, int n, int room, int service, int pass, const char *value);

#endif
