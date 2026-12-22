/* Host check of the Morse trainer C interface the way the ShackBox
 * firmware would drive it: settings file round trip, generator, a training
 * file, the echo trainer, the paddle keyer read back, copy scoring, the
 * QSO bot, the games, progress and the audiobook reader. Throughout, the
 * transmit keyer must stay idle (the trainer never transmits).
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_cw.h"
#include "shackbox_morse.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL morse: %s\n", msg); fails++; } } while (0)
#define TX_IDLE() CHECK(!sbx_cw_busy() && !sbx_cw_ptt(), "transmit keyer moved")

int main(void)
{
    char out[256];
    uint8_t file[1024];

    /* The state lives in a work area the firmware lends while the page is
     * open: nothing works before it, everything after. */
    CHECK(sbx_morse_get(SBX_MORSE_WPM) == -1 && sbx_morse_key_tick(1, 0) == 0, "no work area: refused");
    uint32_t wsize = sbx_morse_work_size();
    void *work = malloc(wsize + 1);
    CHECK(work && sbx_morse_work_init((char *)work + 1, wsize) == 0, "work area lent (odd address)");
    if (fails) return 1;

    /* Settings: refused out of range, saved and loaded, damage = defaults. */
    sbx_morse_defaults();
    CHECK(sbx_morse_set(SBX_MORSE_WPM, 25) == 0, "set wpm");
    CHECK(sbx_morse_set(SBX_MORSE_WPM, 61) == -2, "wpm 61 refused");
    CHECK(sbx_morse_set(SBX_MORSE_CHAR_WPM, 20) == -3, "char wpm conflict");
    CHECK(sbx_morse_set_call("N0CALL") == 0, "call");
    int n = sbx_morse_settings_save(file, sizeof file);
    CHECK(n == sbx_morse_settings_bytes(), "settings size");
    sbx_morse_defaults();
    CHECK(sbx_morse_settings_load(file, n) == 0 && sbx_morse_get(SBX_MORSE_WPM) == 25, "settings load");
    file[10] ^= 0x40;
    CHECK(sbx_morse_settings_load(file, n) == 2 && sbx_morse_get(SBX_MORSE_WPM) == 20, "damaged settings");
    sbx_morse_set_call("N0CALL");

    /* Generator: same seed, same text. */
    char a[5][64], b[5][64];
    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    sbx_morse_gen_start(SBX_MORSE_GEN_CALLS, 42, 0);
    for (int i = 0; i < 5; i++) sbx_morse_gen_next(a[i], 64);
    sbx_morse_gen_start(SBX_MORSE_GEN_CALLS, 42, 0);
    for (int i = 0; i < 5; i++) sbx_morse_gen_next(b[i], 64);
    CHECK(memcmp(a, b, sizeof a) == 0 && strlen(a[0]) >= 3, "deterministic calls");

    /* Training file. */
    static const char bad[] = "CQ\nHI # THERE\n";
    CHECK(sbx_morse_file_lend((const uint8_t *)bad, (int)strlen(bad)) == -6 &&
          sbx_morse_file_error_line() == 2, "bad file refused with its line");
    static const char good[] = "# words\nOAK ELM\nPINE\n";
    CHECK(sbx_morse_file_lend((const uint8_t *)good, (int)strlen(good)) == 2, "good file");
    sbx_morse_gen_start(SBX_MORSE_GEN_FILE, 1, 0);
    sbx_morse_gen_next(out, sizeof out); CHECK(!strcmp(out, "OAK"), "file word 1");
    sbx_morse_gen_next(out, sizeof out); CHECK(!strcmp(out, "ELM"), "file word 2");
    sbx_morse_gen_next(out, sizeof out); CHECK(!strcmp(out, "PINE"), "file word 3");
    sbx_morse_file_release();

    /* Echo: a run of right answers speeds it up. */
    sbx_morse_set(SBX_MORSE_ECHO_AFTER, 2);
    sbx_morse_echo_start();
    int w0 = sbx_morse_echo_wpm();
    for (int i = 0; i < 4; i++) {
        sbx_morse_echo_prompt("K1ABC");
        CHECK(sbx_morse_echo_answer("k1abc") == 1, "echo right");
    }
    CHECK(sbx_morse_echo_wpm() > w0, "echo sped up");
    sbx_morse_echo_prompt("K1ABC");
    int w1 = sbx_morse_echo_wpm();
    CHECK(sbx_morse_echo_answer("K1AB") == 0 && sbx_morse_echo_wpm() < w1, "echo miss slows");
    TX_IDLE();

    /* Paddle: dit paddle held through two dits: "I". */
    sbx_morse_set(SBX_MORSE_WPM, 20);
    sbx_morse_key_start();
    int tone = 0;
    for (int t = 0; t < 2000; t++) {
        tone += sbx_morse_key_tick(t < 150, 0);
        TX_IDLE();
    }
    sbx_morse_key_flush();
    sbx_morse_key_read(out, sizeof out);
    /* A word space follows once the key has been idle long enough. */
    CHECK((!strcmp(out, "I") || !strcmp(out, "I ")) && tone == 120, "paddle keys I");

    /* Copy scoring. */
    sbx_morse_copy_t c;
    CHECK(sbx_morse_copy_score("CQ DE K1ABC", "CQ DE K1AVC", &c) == 0 &&
          c.sent == 9 && c.errors == 1 && c.cer_permille == 111, "copy score");

    /* QSO bot. */
    sbx_morse_qso_start(7, 1);
    sbx_morse_qso_reply(out, sizeof out);
    CHECK(!strncmp(out, "CQ", 2), "bot CQ");
    char call[16];
    sbx_morse_qso_call(call, sizeof call);
    char msg[64];
    snprintf(msg, sizeof msg, "%s DE N0CALL K", call);
    sbx_morse_qso_hear(msg);
    sbx_morse_qso_reply(out, sizeof out);
    CHECK(!strncmp(out, "N0CALL DE", 9), "bot answers");
    TX_IDLE();

    /* Falling letters: play a few seconds, key what falls. */
    sbx_morse_game_start(3);
    int points = 0;
    for (int t = 0; t < 200; t++) {
        sbx_morse_game_tick(50);
        for (int i = 0; i < 8; i++) {
            int x, y;
            if (sbx_morse_game_letter(i, out, sizeof out, &x, &y) == 1) {
                int p = sbx_morse_game_key(out);
                if (p > 0) points += p;
            }
        }
    }
    int score, lives, level;
    CHECK(sbx_morse_game_status(&score, &lives, &level) == 0 && score == points &&
          points > 0 && lives == 3, "falling letters");
    CHECK(sbx_morse_record_scores() & (1 << SBX_MORSE_BEST_FALLING), "high score");
    TX_IDLE();

    /* Progress round trip. */
    n = sbx_morse_progress_save(file, sizeof file);
    sbx_morse_reset_scores();
    CHECK(sbx_morse_progress_load(file, n) == 0 && sbx_morse_best(SBX_MORSE_BEST_FALLING) == score,
          "progress load");

    /* Audiobook, pushed 5 bytes at a time, then resumed at sentence 2. */
    static const char book[] = "Chapter 1\nOne. Two? Three!\n";
    uint64_t starts[8];
    int got = 0, ch, hd;
    sbx_morse_book_start(0, 0);
    int at = 0, len = (int)strlen(book);
    while (at < len) {
        int k = len - at < 5 ? len - at : 5;
        at += sbx_morse_book_push((const uint8_t *)book + at, k);
        if (got < 8 && sbx_morse_book_sentence(out, sizeof out, &starts[got], &ch, &hd) > 0) got++;
    }
    sbx_morse_book_finish();
    while (got < 8 && sbx_morse_book_sentence(out, sizeof out, &starts[got], &ch, &hd) > 0) {
        got++;
        sbx_morse_book_finish();
    }
    CHECK(got == 4 && starts[1] == 10 && starts[2] == 15, "book sentences");
    sbx_morse_book_start(starts[2], 1);
    const char *rest = book + starts[2];
    int used = sbx_morse_book_push((const uint8_t *)rest, (int)strlen(rest));
    sbx_morse_book_sentence(out, sizeof out, &starts[5], &ch, &hd);
    CHECK(used > 0 && !strcmp(out, "TWO?") && ch == 1, "book resume");
    TX_IDLE();

    if (fails) return 1;
    /* Falling letters: accuracy, save and resume. */
    int hits, wrong, landed, run;
    CHECK(sbx_morse_game_accuracy(&hits, &wrong, &landed, &run) == 1000 &&
          hits > 0 && wrong == 0 && landed == 0, "game accuracy");
    uint8_t gsave[64];
    CHECK(sbx_morse_game_save_bytes() == 64 && sbx_morse_game_save(gsave, sizeof gsave) == 64,
          "game save");
    sbx_morse_game_start(99);
    CHECK(sbx_morse_game_load(gsave, 64) == 0 && sbx_morse_game_status(&score, &lives, &level) == 0 &&
          score == points, "game resume");
    gsave[20] ^= 1;
    CHECK(sbx_morse_game_load(gsave, 64) == -1, "damaged game refused");
    TX_IDLE();

    /* QSO copy check of the bot's over. */
    sbx_morse_qso_start(7, 1);
    sbx_morse_qso_call(call, sizeof call);
    snprintf(msg, sizeof msg, "%s DE N0CALL K", call);
    sbx_morse_qso_hear(msg);
    sbx_morse_qso_reply(out, sizeof out);
    sbx_morse_qso_check_t qc;
    int facts = sbx_morse_qso_facts();
    CHECK(sbx_morse_qso_check(out, &qc) == 0 && qc.sent == facts && qc.right == facts &&
          qc.copy.errors == 0 && (facts & SBX_MORSE_FACT_CALL), "qso copy check");
    char fv[32];
    CHECK(sbx_morse_qso_fact(SBX_MORSE_FACT_CALL, fv, sizeof fv) > 0 && !strcmp(fv, call), "qso fact");
    CHECK(sbx_morse_qso_check("", &qc) == 0 && qc.right == 0, "qso empty copy");
    TX_IDLE();

    /* Book: pause, paragraph, saved place, timing. */
    static const char para[] = "One a. One b.\n\nTwo a.\n";
    sbx_morse_book_start(0, 0);
    sbx_morse_book_pause(1);
    int used2 = sbx_morse_book_push((const uint8_t *)para, (int)strlen(para));
    CHECK(sbx_morse_book_sentence(out, sizeof out, &starts[0], &ch, &hd) == 0 && sbx_morse_book_paused(),
          "book paused");
    sbx_morse_book_pause(0);
    int np = 0, flags[4];
    for (;;) {
        if (np < 4 && sbx_morse_book_sentence(out, sizeof out, &starts[np], &ch, &hd) > 0) {
            flags[np++] = sbx_morse_book_paragraph();
            continue;
        }
        if (used2 >= (int)strlen(para)) break;
        used2 += sbx_morse_book_push((const uint8_t *)para + used2, (int)strlen(para) - used2);
    }
    sbx_morse_book_finish();
    if (np < 4 && sbx_morse_book_sentence(out, sizeof out, &starts[np], &ch, &hd) > 0)
        flags[np++] = sbx_morse_book_paragraph();
    CHECK(np == 3 && flags[0] == 1 && flags[1] == 0 && flags[2] == 1, "book paragraphs");
    uint64_t ps; int pc, pp;
    CHECK(sbx_morse_book_back_para(&ps, &pc, &pp) == 0 && ps == 0 && pp == 1, "book back a paragraph");
    uint8_t mk[32];
    uint64_t ms; int mc, mp;
    CHECK(sbx_morse_book_mark_save(mk, sizeof mk) == sbx_morse_book_mark_bytes() &&
          sbx_morse_book_mark_load(mk, 20, &ms, &mc, &mp) == 0 && ms == 15 && mp == 1, "book mark");
    mk[0] ^= 1;
    CHECK(sbx_morse_book_mark_load(mk, 20, &ms, &mc, &mp) == -1, "damaged mark refused");
    sbx_morse_book_start_para(ps, pc, pp);
    sbx_morse_timing_t tm;
    CHECK(sbx_morse_book_timing(&tm) == 0 && tm.char_wpm >= tm.wpm && tm.wpm >= 5, "book timing");
    TX_IDLE();

    sbx_morse_work_done();
    CHECK(sbx_morse_get(SBX_MORSE_WPM) == -1 && sbx_morse_gen_next(out, sizeof out) == -1, "work area taken back: refused");
    free(work);
    if (fails) return 1;

    printf("PASS morse: settings, generator, file, echo, paddle, copy, QSO bot and copy check, game with save, progress, book with paragraphs and marks; transmit keyer idle throughout\n");
    return 0;
}
