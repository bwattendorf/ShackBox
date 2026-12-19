/* The BBS's web page, wifi/bbs_page.html, in APP.BIN gzip-compressed as
 * bbs_page[] .. bbs_page_end[] (web.c, GET /bbs). The Makefile packs it
 * (tools/web_gz.py, into build/gz) and rebuilds this when it changes. */
    .section .rodata.bbs_page, "a"
    .global bbs_page, bbs_page_end
bbs_page:
    .incbin "bbs_page.html.gz"
bbs_page_end:
