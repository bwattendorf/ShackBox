/* What a browser takes: its Accept-Encoding (web.c serves its pages
 * gzip-compressed, tools/web_gz.py) */
#ifndef WEB_ENC_H
#define WEB_ENC_H

/* 1 if the Accept-Encoding header's value @v (up to the end of its line)
 * takes gzip: "gzip" or "x-gzip" named and not ";q=0", or failing that
 * "*" with a q above 0 (RFC 9110, 12.5.3). 0 if not, or @v is 0 (no
 * Accept-Encoding: the page is not sent, web.c) */
int web_takes_gzip(const char *v);

#endif
