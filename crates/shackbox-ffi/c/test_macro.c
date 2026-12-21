/* Host check of the shared text macros C interface the way a keyboard-mode
 * page would call it: load a file with bad lines, expand, check, save.
 * Nothing is keyed and no mode is called: the expanded text is only
 * compared.   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_macro.h"

#define FAIL(n, ...) do { printf("FAIL macro %d: ", n); printf(__VA_ARGS__); printf("\n"); return n; } while (0)

int main(void)
{
    static const char file[] =
        "# test file\r\n"
        "RTTY;4;RIG;RIG IS IC-705<NL>\r\n"
        "SSTV;1;X;Y\n"                         /* line 3: not a mode */
        "CW;2;TU;TU <CALL> 5NN <SERIAL> <BK>\n"
        "HELL;1;X;A;B\n"                       /* line 5: ';' not in the font */
        "psk63;3;bye;73 <NAME>, <CALL> de <MYCALL> sk\n";
    struct sbx_macro_bad bad[4];
    int nb = -1;
    /* The macros in lent memory at an odd address; short or NULL refused. */
    uint32_t need = sbx_macro_work_size();
    unsigned char *mem = malloc(need + 1);
    if (!mem) FAIL(20, "no memory");
    void *w = mem + 1;
    if (sbx_macro_work_init(NULL, need) != -1 || sbx_macro_work_init(w, need - 1) != -2) FAIL(21, "refusals");
    if (sbx_macro_load_in(w, "CW;1;A;B", 8, bad, 4, &nb) != SBX_MACRO_E_WORK || nb != 0) FAIL(22, "not made yet");
    if (sbx_macro_work_init(w, need) != 0) FAIL(23, "init");
    int applied = sbx_macro_load_in(w, file, (int)strlen(file), bad, 4, &nb);
    if (applied != 3 || nb != 2) FAIL(1, "applied %d, bad %d", applied, nb);
    if (bad[0].line != 3 || bad[0].code != SBX_MACRO_E_MODE) FAIL(2, "line %d code %d", bad[0].line, bad[0].code);
    if (bad[1].line != 5 || bad[1].code != SBX_MACRO_E_SEND || bad[1].at != 1)
        FAIL(3, "line %d code %d at %d", bad[1].line, bad[1].code, bad[1].at);

    struct sbx_macro_ctx c = { "N0CALL", "Al", "Springfield", "JJ00", "k1abc", "Bo", "599", 7, 2026, 12, 20, 14, 5 };
    char out[300];
    int at = 0;
    int n = sbx_macro_expand_in(w, SBX_MACRO_CW, 1, &c, out, (int)sizeof out, &at);
    if (n != 21 || strcmp(out, "TU K1ABC 5NN 007 <BK>") != 0) FAIL(4, "%d \"%s\"", n, out);
    n = sbx_macro_expand_in(w, SBX_MACRO_PSK, 2, &c, out, (int)sizeof out, &at);
    if (n < 0 || strcmp(out, "73 Bo, K1ABC de N0CALL sk") != 0) FAIL(5, "%d \"%s\"", n, out);
    n = sbx_macro_expand_in(w, SBX_MACRO_RTTY, 0, &c, out, (int)sizeof out, &at);   /* the default CQ */
    if (n <= 0 || strstr(out, "CQ CQ CQ DE N0CALL N0CALL N0CALL") == NULL) FAIL(6, "%d \"%s\"", n, out);
    c.name = NULL;
    n = sbx_macro_expand_in(w, SBX_MACRO_PSK, 2, &c, out, (int)sizeof out, &at);
    if (n != SBX_MACRO_E_EMPTY || at != 3 || out[0]) FAIL(7, "%d at %d", n, at);
    if (sbx_macro_check(SBX_MACRO_HELL, "HI <NL>", &at) != SBX_MACRO_E_SEND || at != 3) FAIL(8, "at %d", at);
    if (sbx_macro_set_in(w, SBX_MACRO_OLIVIA, 7, "SKED", "QRV <UTC>z", &at) != 0) FAIL(9, "set");
    n = sbx_macro_expand_text(SBX_MACRO_OLIVIA, "<DATE> <UTC>", &c, out, (int)sizeof out, &at);
    if (n != 15 || strcmp(out, "2026-12-20 1405") != 0) FAIL(10, "%d \"%s\"", n, out);

    static char saved[16384];
    if (sbx_macro_file_max() + 1 > (int)sizeof saved) FAIL(11, "file max %d", sbx_macro_file_max());
    int len = sbx_macro_save_in(w, saved, (int)sizeof saved);
    if (len <= 0 || strstr(saved, "OLIVIA;8;SKED;QRV <UTC>z\n") == NULL) FAIL(12, "%d", len);
    if (sbx_macro_defaults_in(w) != 0) FAIL(15, "defaults");
    if (sbx_macro_load_in(w, saved, len, bad, 4, &nb) != 5 * SBX_MACRO_SLOTS || nb != 0) FAIL(13, "reload bad %d", nb);
    char label[SBX_MACRO_LABEL_MAX + 1], text[SBX_MACRO_TEXT_MAX + 1];
    if (sbx_macro_get_in(w, SBX_MACRO_RTTY, 3, label, (int)sizeof label, text, (int)sizeof text) < 0
        || strcmp(label, "RIG") != 0 || strcmp(text, "RIG IS IC-705<NL>") != 0) FAIL(14, "%s / %s", label, text);
    sbx_macro_work_done(w);
    if (sbx_macro_expand_in(w, SBX_MACRO_CW, 1, &c, out, (int)sizeof out, &at) != SBX_MACRO_E_WORK || out[0])
        FAIL(16, "done but used");
    free(mem);
    printf("PASS macro: file with 2 bad lines by number, 5 expansions, save and reload of %d bytes; nothing keyed\n", len);
    return 0;
}
