/* The HamClock web page (docs/HAMCLOCK_WEB.md): wifi/hamclock_page.html
 * and wifi/hamclock.js in APP.BIN gzip-compressed (tools/web_gz.py, into
 * build/gz, as web_page.S's) as hamclock_page[] .. hamclock_page_end[]
 * and hamclock_js[] .. hamclock_js_end[] (web.c, GET /hamclock and
 * /hamclock.js, "Content-Encoding: gzip"). Both from shackbox-modes' web/ (MIT); the page with the
 * console password and the solar upload added. The Makefile rebuilds this
 * when either changes. */
    .section .rodata.hamclock_page, "a"
    .global hamclock_page, hamclock_page_end
hamclock_page:
    .incbin "hamclock_page.html.gz"
hamclock_page_end:
    .global hamclock_js, hamclock_js_end
hamclock_js:
    .incbin "hamclock.js.gz"
hamclock_js_end:
