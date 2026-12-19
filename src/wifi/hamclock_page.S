/* The HamClock web page (docs/HAMCLOCK_WEB.md): wifi/hamclock_page.html
 * and wifi/hamclock.js in APP.BIN as hamclock_page[] .. hamclock_page_end[]
 * and hamclock_js[] .. hamclock_js_end[] (web.c, GET /hamclock and
 * /hamclock.js). Both from shackbox-modes' web/ (MIT); the page with the
 * console password and the solar upload added. The Makefile rebuilds this
 * when either changes. */
    .section .rodata.hamclock_page, "a"
    .global hamclock_page, hamclock_page_end
hamclock_page:
    .incbin "wifi/hamclock_page.html"
hamclock_page_end:
    .global hamclock_js, hamclock_js_end
hamclock_js:
    .incbin "wifi/hamclock.js"
hamclock_js_end:
