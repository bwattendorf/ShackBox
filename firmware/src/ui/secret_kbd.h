/* Typing a password on the radio alone (secret_kbd.c): a popup with every
 * printable ASCII character on it, for one made on a computer (the .p12's
 * from TQSL: small letters and signs too), docs/LOGGING_DESIGN.md B5.4.
 *
 *   PASSWORD OF THE FILE                       12 / 128
 *   [ ************_                        ][ SHOW ]
 *   [1][2][3][4][5][6][7][8][9][0]      [!][@][#][$][%][^][&][*][(][)]
 *   [q][w][e][r][t][y][u][i][o][p]      [-][_][=][+][[][]][{][}][\][|]
 *   [a][s][d][f][g][h][j][k][l][-]      [;][:][']["][,][.][<][>][/][?]
 *   [z][x][c][v][b][n][m][.][ DEL ]     [`][~]               [ DEL ]
 *   [ABC][!#$][ SPACE ][ ENT ][return]  [ABC][abc][ SPACE ][ ENT ][return]
 *
 * Radio only. The field shows '*'; the characters themselves only while SHOW
 * is held down. It is no lv_keyboard, so the web keyboard does not find it
 * (app/web_kbd_lv.c), and it has none of LVGL's text areas, which keep what
 * is typed on the heap. The text is in this file's two buffers and nowhere
 * else, both zeroed on every way out. While it is open the console gives no
 * picture of the screen (ui_private; remote/transfer.c "shot"). An app that
 * serves the web page's screen (wifi/web.c) must not link this before that
 * asks ui_private() too: tools/test_secret_kbd.py. */
#ifndef UI_SECRET_KBD_H
#define UI_SECRET_KBD_H

#define UI_SECRET_MAX 128               /* the most characters there can be */

/* @title over it, @show the SHOW key's word, at most @max characters. ENT
 * closes it and calls @done with the text, which is wiped when @done comes
 * back (@done may open this again); the return key, a touch outside, EXIT
 * and ui_popup_close_all() close it without, the text wiped. */
void ui_secret_kbd_open(const char *title, const char *show, int max, void (*done)(const char *text));

int ui_secret_kbd_now(void);            /* 1 while it is open */

/* any task: 1 while the screen may have a password on it, and until it has
 * been drawn over */
int ui_private(void);

#endif
