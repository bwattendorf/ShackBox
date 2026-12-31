/* Words of decoded Morse put right for the coach (cw_coach.c): a sender's
 * uneven spaces make TIE of DE, W1TSAW of W1BAW, 5C of 5NN. The words are
 * compared as they sound, dots, dashes and gaps, and a wrong gap counts far
 * less than a wrong dot. Only a few words the coach acts on, our own call and
 * the call being worked are looked for; everything else stays as decoded.
 * Pure text: no LVGL, no RTOS, nothing that sends (tests/test_cw_fix.c). */
#ifndef CW_FIX_H
#define CW_FIX_H

/* how far the word(s) @got ("W1 TSAW": a space is a word gap, '*' a character
 * the decoder could not read) are from @want: a gap too many, missing or too
 * long 1 each, an unread character 2 (3 when it is two run together), a wrong, missing or extra dot or dash 3;
 * @most + 1 as soon as it is more than @most */
int cw_fix_far(const char *got, const char *want, int most);

/* the words waiting, @w[0] the oldest of @n (1..3), upper case; @mine our
 * call and @theirs the one worked ("" none). The word meant, into @out
 * (@cap), and how many of the waiting ones it stands for (1..@n). When a word
 * is two run together ("DEK1ABC") the first goes to @out and @rest gets the
 * other, to be asked about next ("" otherwise). @free 1: a name or a town is
 * expected here, so nothing but the calls is put right. */
int cw_fix_word(const char *const *w, int n, const char *mine, const char *theirs, int free, char *out, int cap,
                char *rest);
/* two readings of one call, unread characters filled in from the other
 * ("K1A*C", "K*ABC"): 1 and @out, or 0 when they do not agree */
int cw_fix_merge(const char *a, const char *b, char *out, int cap);

#endif
