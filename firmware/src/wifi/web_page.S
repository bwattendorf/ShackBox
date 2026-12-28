/* The web page, wifi/web_page.html, in APP.BIN gzip-compressed as
 * web_page[] .. web_page_end[] (web.c); the hotspot's, wifi/hotspot_page.html,
 * as hotspot_page[] .. hotspot_page_end[]; the web keyboard's,
 * wifi/kbd_page.html, as kbd_page[] .. kbd_page_end[]; the station page's,
 * wifi/station_page.html, as station_page[] .. station_page_end[]. The Makefile packs them
 * (tools/web_gz.py, into build/gz, which it gives the assembler with -I)
 * and rebuilds this when either changes. */
    .section .rodata.web_page, "a"
    .global web_page, web_page_end
web_page:
    .incbin "web_page.html.gz"
web_page_end:
    .global hotspot_page, hotspot_page_end
hotspot_page:
    .incbin "hotspot_page.html.gz"
hotspot_page_end:
    .global station_page, station_page_end
station_page:
    .incbin "station_page.html.gz"
station_page_end:
    .global kbd_page, kbd_page_end
kbd_page:
    .incbin "kbd_page.html.gz"
kbd_page_end:
