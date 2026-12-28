/* The BBS's games: see bbs_game.h */
#include "bbs_game.h"
#include "lib.h"

enum { NONE, GUESS, HANGMAN, TICTAC, LANDER, STORY };
static const char *const built_in[] = { [GUESS] = "GUESS", [HANGMAN] = "HANGMAN", [TICTAC] = "TICTAC",
                                        [LANDER] = "LANDER" };
static const char *const about[] = { [GUESS] = "a number from 1 to 100", [HANGMAN] = "a radio word",
                                     [TICTAC] = "noughts and crosses", [LANDER] = "land on the moon" };
#define SHORT_N 4

/* an adventure's: what it waits for */
enum { PLAY, LOAD, LOAD_KEPT, SAVING, RESTORING, LEAVING, LAST };

#define STEPS 20000                     /* a poll's instructions: Zork's turns take under 5000 */

/* ------------------------------------------------------------ text */

void bbs_out_s(struct bbs_out *o, const char *s)
{
    while (*s && o->n < o->size)
        o->p[o->n++] = *s++;
}

void bbs_out_f(struct bbs_out *o, const char *fmt, ...)
{
    char t[160];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    bbs_out_s(o, t);
}

static int game_up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int game_same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (game_up(*a) != game_up(*b))
            return 0;
    return *a == *b;
}

static unsigned game_rnd(struct bbs_game *g, unsigned max)       /* 1..max */
{
    g->rnd ^= g->rnd << 13;
    g->rnd ^= g->rnd >> 17;
    g->rnd ^= g->rnd << 5;
    return (g->rnd >> 8) % max + 1;
}

static int game_number(const char *s, int *v)
{
    int n = 0, k = 0;

    while (*s == ' ')
        s++;
    for (; s[k] >= '0' && s[k] <= '9' && k < 4; k++)
        n = n * 10 + s[k] - '0';
    while (s[k] == ' ')
        k++;
    *v = n;
    return k && !s[k] ? 0 : -1;
}

/* ------------------------------------------------------------ the short games */

static const char *const words[] = {
    "ANTENNA", "REPEATER", "PACKET", "IONOSPHERE", "CAPACITOR", "OSCILLATOR", "SIDEBAND", "BANDWIDTH", "BALUN",
    "FREQUENCY", "MODULATION", "TRANSCEIVER", "RESISTOR", "WAVEGUIDE", "SATELLITE", "BEACON", "DIPOLE", "KEYER",
    "SQUELCH", "PROPAGATION", "INDUCTOR", "FELDHELL", "SUNSPOT", "HARMONIC", "ATTENUATOR", "CRYSTAL", "FERRITE",
    "GROUNDWAVE", "HANDHELD", "IMPEDANCE", "LOGBOOK", "MICROPHONE",
};
#define WORDS (int)(sizeof words / sizeof words[0])
#define MISSES 7

static void hang_show(const struct bbs_game *g, struct bbs_out *o)
{
    const char *w = words[g->a];

    for (int i = 0; w[i]; i++) {
        char c[3] = { g->b >> (w[i] - 'A') & 1 ? w[i] : '_', ' ', 0 };

        bbs_out_s(o, c);
    }
    bbs_out_f(o, "  misses left: %d. A letter?\r", MISSES - g->c);
}

static void tic_show(const struct bbs_game *g, struct bbs_out *o)
{
    for (int r = 0; r < 3; r++) {
        char t[] = " . . .\r";

        for (int c = 0; c < 3; c++)
            t[1 + 2 * c] = g->t[3 * r + c] ? g->t[3 * r + c] : (char)('1' + 3 * r + c);
        bbs_out_s(o, t);
    }
}

static const uint8_t rows[8][3] = { { 0, 1, 2 }, { 3, 4, 5 }, { 6, 7, 8 }, { 0, 3, 6 },
                                    { 1, 4, 7 }, { 2, 5, 8 }, { 0, 4, 8 }, { 2, 4, 6 } };

/* the free square that makes three of @who's, or -1; *@won: there are three */
static int tic_third(const struct bbs_game *g, char who, int *won)
{
    int at = -1;

    *won = 0;
    for (int k = 0; k < 8; k++) {
        int n = 0, gap = -1;

        for (int i = 0; i < 3; i++) {
            char c = g->t[rows[k][i]];

            if (c == who)
                n++;
            else if (!c)
                gap = rows[k][i];
        }
        if (n == 3)
            *won = 1;
        if (n == 2 && gap >= 0)
            at = gap;
    }
    return at;
}

static int tic_ours(struct bbs_game *g)
{
    static const uint8_t best[] = { 4, 0, 2, 6, 8, 1, 3, 5, 7 };
    int won, at = tic_third(g, 'O', &won);

    if (at < 0)
        at = tic_third(g, 'X', &won);
    for (int i = 0; at < 0 && i < 9; i++)
        if (!g->t[best[i]])
            at = best[i];
    return at;
}

static void land_show(const struct bbs_game *g, struct bbs_out *o)
{
    bbs_out_f(o, "Height %d m, falling %d m/s, fuel %d. Burn 0-9?\r", g->a, g->b, g->c);
}

static void short_start(struct bbs_game *g, struct bbs_out *o)
{
    memset(g->t, 0, sizeof g->t);
    g->c = 0;
    switch (g->kind) {
    case GUESS:
        g->a = (int)game_rnd(g, 100);
        bbs_out_s(o, "I have a number from 1 to 100. Your guess? (/Q leaves)\r");
        break;
    case HANGMAN:
        g->a = (int)game_rnd(g, (unsigned)WORDS) - 1;
        g->b = 0;
        hang_show(g, o);
        break;
    case TICTAC:
        bbs_out_s(o, "You are X. Which square, 1-9?\r");
        tic_show(g, o);
        break;
    case LANDER:
        g->a = 100;
        g->b = 10;
        g->c = 60;
        bbs_out_s(o, "The moon adds 2 m/s every second; each unit burned takes 1 off. Touch down at 3 m/s or less.\r");
        land_show(g, o);
        break;
    }
}

/* 1: over */
static int short_line(struct bbs_game *g, const char *s, struct bbs_out *o)
{
    int v, won, full = 1;

    while (*s == ' ')
        s++;
    switch (g->kind) {
    case GUESS:
        if (game_number(s, &v) || v < 1 || v > 100) {
            bbs_out_s(o, "A number from 1 to 100\r");
            return 0;
        }
        g->c++;
        if (v == g->a) {
            bbs_out_f(o, "Yes! %d, in %d %s.\r", v, g->c, g->c == 1 ? "guess" : "guesses");
            return 1;
        }
        bbs_out_s(o, v < g->a ? "Higher\r" : "Lower\r");
        return 0;
    case HANGMAN: {
        const char *w = words[g->a];
        int c = game_up(*s), in = 0, left = 0;

        if (c < 'A' || c > 'Z' || s[1]) {
            bbs_out_s(o, "One letter, A to Z\r");
            return 0;
        }
        if (g->b >> (c - 'A') & 1) {
            bbs_out_f(o, "%c again? ", c);
        } else {
            g->b |= 1 << (c - 'A');
            for (int i = 0; w[i]; i++)
                in |= w[i] == c;
            g->c += !in;
        }
        for (int i = 0; w[i]; i++)
            left |= !(g->b >> (w[i] - 'A') & 1);
        if (!left || g->c >= MISSES) {
            bbs_out_f(o, left ? "Out of misses. It was %s.\r" : "%s! Well done.\r", w);
            return 1;
        }
        hang_show(g, o);
        return 0;
    }
    case TICTAC:
        if (game_number(s, &v) || v < 1 || v > 9 || g->t[v - 1]) {
            bbs_out_s(o, "A free square, 1-9\r");
            return 0;
        }
        g->t[v - 1] = 'X';
        tic_third(g, 'X', &won);
        if (won) {
            tic_show(g, o);
            bbs_out_s(o, "You win!\r");
            return 1;
        }
        if ((v = tic_ours(g)) >= 0)
            g->t[v] = 'O';
        tic_show(g, o);
        tic_third(g, 'O', &won);
        for (int i = 0; i < 9; i++)
            full &= !!g->t[i];
        if (won || full)
            bbs_out_s(o, won ? "I win.\r" : "A draw.\r");
        return won || full;
    default:
        if (game_number(s, &v) || v > 9) {
            bbs_out_s(o, "Burn 0 to 9\r");
            return 0;
        }
        if (v > g->c)
            v = g->c;
        g->c -= v;
        g->b += 2 - v;
        g->a -= g->b;
        if (g->a > 0) {
            land_show(g, o);
            return 0;
        }
        if (g->b <= 3)
            bbs_out_f(o, "The Eagle has landed, at %d m/s, %d fuel left!\r", g->b, g->c);
        else
            bbs_out_f(o, "A new crater, at %d m/s.\r", g->b);
        return 1;
    }
}

/* ------------------------------------------------------------ the adventures */

/* a kept game's file: the caller's call, and a letter and two digits that
 * go with the adventure: S the player's SAVE, A as it was left */
static void kept_name(const struct bbs_game *g, char kind, char *out)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned h = 0;
    int n = 0;

    for (int i = 0; g->name[i]; i++)
        h = h * 31 + (unsigned char)g->name[i];
    for (; g->caller[n] && n < 6; n++)
        out[n] = g->caller[n];
    out[n++] = '.';
    out[n++] = kind;
    out[n++] = hex[h >> 4 & 15];
    out[n++] = hex[h & 15];
    out[n] = 0;
}

static void over(struct bbs_game *g)
{
    if (g->io) {
        g->io->gone(g->story);
        g->io->gone(g->orig);
        g->io->gone(g->keep);
        g->io->gone(g->z);
    }
    g->story = g->orig = g->keep = 0;
    g->z = 0;
    g->kind = NONE;
}

static void word_out(struct bbs_game *g, struct bbs_out *o)
{
    if (g->col && g->col + g->nw > g->width) {
        bbs_out_s(o, "\r");
        g->col = 0;
    }
    g->word[g->nw] = 0;
    bbs_out_s(o, g->word);
    g->col += g->nw;
    g->nw = 0;
}

/* a game's text, its lines broken between words */
static void wrapped(struct bbs_game *g, const char *s, int n, struct bbs_out *o)
{
    for (int i = 0; i < n; i++) {
        if (s[i] == '\r') {
            word_out(g, o);
            bbs_out_s(o, "\r");
            g->col = 0;
        } else if (s[i] == ' ') {
            word_out(g, o);
            if (g->col < g->width) {
                bbs_out_s(o, " ");
                g->col++;
            }
        } else {
            if (g->nw >= (int)sizeof g->word - 1 || g->nw >= g->width)
                word_out(g, o);
            g->word[g->nw++] = s[i];
        }
    }
}

static int ask(struct bbs_game *g, int op, char kind, uint32_t n)
{
    char name[13];

    kept_name(g, kind, name);
    return g->io->ask(op, name, g->keep, n);
}

/* the game as it stands to the card under @kind; -1 not asked */
static int keep(struct bbs_game *g, char kind)
{
    int n = zm_state_put(g->z, g->keep, g->keep_n);

    return n < 0 ? -1 : ask(g, BBS_IO_WRITE, kind, (uint32_t)n);
}

static void last_job(struct bbs_game *g)        /* it ended by itself: nothing to go on with */
{
    g->st = LAST;
    if (ask(g, BBS_IO_DEL, 'A', 0))
        over(g);
}

static void loaded(struct bbs_game *g, int r, struct bbs_out *o)
{
    uint32_t dyn = r > 0 && (uint32_t)r <= g->size ? zm_dyn_size(g->story, (uint32_t)r) : 0;

    if (!dyn) {
        bbs_out_f(o, "%s: not read, or not a version 3 game\r", g->name);
        over(g);
        return;
    }
    g->keep_n = (ZM_STATE_MAX(dyn) + 511) & ~511u;
    if (!(g->orig = g->io->mem(dyn)) || !(g->keep = g->io->mem(g->keep_n)) ||
        zm_open(g->z, g->story, (uint32_t)r, g->orig, g->rnd)) {
        bbs_out_s(o, "No memory for it now\r");
        over(g);
        return;
    }
    g->st = LOAD_KEPT;
    if (g->fresh || ask(g, BBS_IO_READ, 'A', g->keep_n))
        g->st = PLAY;
}

static void card_answer(struct bbs_game *g, struct bbs_out *o)
{
    int st = g->st, r = g->io->done(), ok;

    if (r == BBS_IO_BUSY)
        return;
    g->st = PLAY;
    switch (st) {
    case LOAD: loaded(g, r, o); break;
    case LOAD_KEPT:
        if (r > 0 && !zm_state_get(g->z, g->keep, (uint32_t)r)) {
            bbs_out_s(o, "Your game goes on where you left it. LOOK shows where; /NEW starts over, /Q leaves.\r>");
            zm_result(g->z, 1);
        } else {
            bbs_out_s(o, "/Q leaves the game (it is kept for you)\r\r");
        }
        break;
    case SAVING: zm_result(g->z, r >= 0); break;
    case RESTORING:
        ok = r > 0 && !zm_state_get(g->z, g->keep, (uint32_t)r);
        if (ok && g->z->state == ZM_READ)
            bbs_out_s(o, ">");
        zm_result(g->z, ok);
        break;
    case LEAVING:
        bbs_out_s(o, r >= 0 ? "Your game is kept: G again goes on\r" : "Your game could not be kept\r");
        over(g);
        break;
    default: over(g); break;
    }
}

static void story_poll(struct bbs_game *g, struct bbs_out *o)
{
    static char t[256];                 /* one task's */
    int n, st;

    if (g->st != PLAY) {
        card_answer(g, o);
        return;
    }
    if (g->closing) {                   /* to the game's next question, its text dropped; then kept */
        g->z->out_n = 0;
        if (g->z->state == ZM_SAVE || g->z->state == ZM_RESTORE)
            zm_result(g->z, 0);
        if (zm_run(g->z, STEPS) == ZM_READ && g->a) {
            g->st = LEAVING;
            if (keep(g, 'A'))
                over(g);
        } else if (g->z->state != ZM_RUN || !g->a) {
            over(g);                    /* ended, or not a line played: what was kept stays */
        }
        return;
    }
    st = zm_run(g->z, STEPS);
    while (o->size - o->n >= 2 * (int)sizeof t && (n = zm_take(g->z, t, sizeof t)))
        wrapped(g, t, n, o);
    if (st == ZM_RUN || g->z->out_n)
        return;
    word_out(g, o);
    if (st == ZM_SAVE) {
        g->st = SAVING;
        if (keep(g, 'S')) {
            g->st = PLAY;
            zm_result(g->z, 0);
        }
    } else if (st == ZM_RESTORE) {
        g->st = RESTORING;
        if (ask(g, BBS_IO_READ, 'S', g->keep_n)) {
            g->st = PLAY;
            zm_result(g->z, 0);
        }
    } else if (st == ZM_QUIT || st == ZM_ERROR) {
        bbs_out_s(o, st == ZM_QUIT ? "\r" : "\rThe game stopped: something in it is not right\r");
        last_job(g);
    }
}

/* ------------------------------------------------------------ for bbs_cmd.c */

void bbs_game_menu(const struct bbs_file *f, int n, struct bbs_out *o)
{
    for (int i = 0; i < n; i++) {
        char t[13];
        int k = 0;

        for (; f[i].name[k] && f[i].name[k] != '.' && k < 12; k++)
            t[k] = f[i].name[k];
        t[k] = 0;
        bbs_out_f(o, "%2d %s - text adventure\r", i + 1, t);
    }
    for (int i = 1; i <= SHORT_N; i++)
        bbs_out_f(o, "%2d %s - %s\r", n + i, built_in[i], about[i]);
    bbs_out_s(o, "G and its number or name plays; /Q leaves a game\r");
}

int bbs_game_start(struct bbs_game *g, const struct bbs_io *io, const char *what, const struct bbs_file *f, int n,
                   const char *caller, int width)
{
    int v, at = -1;

    memset(g, 0, sizeof *g);
    g->io = io;
    g->width = (uint8_t)width;
    g->rnd = io->seed() | 1;
    while (*what == ' ')
        what++;
    if (!game_number(what, &v)) {
        at = v - 1;
    } else {
        for (int i = 0; i < n + SHORT_N; i++) {
            char t[13];
            int k = 0;

            if (i < n) {
                for (; f[i].name[k] && f[i].name[k] != '.' && k < 12; k++)
                    t[k] = f[i].name[k];
                t[k] = 0;
            }
            if (game_same(what, i < n ? t : built_in[i - n + 1]))
                at = i;
        }
    }
    if (at < 0 || at >= n + SHORT_N)
        return -1;
    if (at >= n) {
        g->kind = (uint8_t)(at - n + 1);
        g->fresh = 1;
        return 0;
    }
    memcpy(g->caller, caller, sizeof g->caller - 1);
    memcpy(g->name, f[at].name, sizeof g->name - 1);
    g->kind = STORY;
    g->st = LOAD;
    g->size = (f[at].size + 511) & ~511u;
    if (!f[at].size || f[at].size > ZM_SIZE_MAX || !(g->z = io->mem(sizeof *g->z)) || !(g->story = io->mem(g->size)) ||
        io->ask(BBS_IO_READ, g->name, g->story, g->size)) {
        over(g);
        return -2;
    }
    return 0;
}

int bbs_game_on(const struct bbs_game *g)
{
    return g->kind != NONE;
}

int bbs_game_wants(const struct bbs_game *g)
{
    if (g->kind != STORY)
        return g->kind != NONE && !g->fresh;
    return g->st == PLAY && !g->closing && g->z->state == ZM_READ && !g->z->out_n;
}

void bbs_game_line(struct bbs_game *g, const char *line, struct bbs_out *o)
{
    if (game_same(line, "/Q")) {
        bbs_game_leave(g);
    } else if (g->kind != STORY) {
        if (game_same(line, "/NEW"))
            short_start(g, o);
        else if (short_line(g, line, o))
            g->kind = NONE;
    } else if (game_same(line, "/NEW")) {
        g->col = 0;
        zm_restart(g->z);
    } else {
        g->col = 0;                     /* the caller's own line ended theirs */
        g->a = 1;                       /* played: worth keeping */
        zm_line(g->z, line);
    }
}

void bbs_game_poll(struct bbs_game *g, struct bbs_out *o)
{
    if (g->kind == STORY) {
        story_poll(g, o);
    } else if (g->kind != NONE && g->fresh) {
        g->fresh = 0;
        short_start(g, o);
    }
}

void bbs_game_leave(struct bbs_game *g)
{
    if (g->kind == STORY)
        g->closing = 1;                 /* a card job under way first, then this one */
    else
        g->kind = NONE;
}
