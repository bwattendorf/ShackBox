/* LOG SEND's certificate page, wifi/cert_page.html, gzip-compressed as
 * cert_page[] .. cert_page_end[] (cert_web.c); packed by the Makefile, as
 * web_page.S's */
    .section .rodata.cert_page, "a"
    .global cert_page, cert_page_end
cert_page:
    .incbin "cert_page.html.gz"
cert_page_end:
