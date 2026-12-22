/* The shared text of an HTTPS GET (https_get.c): build the request line
 * and headers, and read the answer's status, body start and length. It is
 * the thin layer every Wi-Fi fetch shares -- the weather and propagation
 * pages, PSKReporter spotting's companion reads, and "who heard my call"
 * (app/heard.c) -- so those do not each spell their own HTTP.
 *
 * THERE IS NO SOCKET OR TLS HERE. The Wi-Fi task opens the connection
 * (wifi/tcp_stream.h, secure), sends the bytes this builds, and reads the
 * answer back through these; keeping the text apart means the host test
 * (tests/test_https_get.c) runs it and the connection code is written
 * once. Pure C, no RTOS. */
#ifndef HTTPS_GET_H
#define HTTPS_GET_H

#include <stdint.h>

/* Build "GET <path> HTTP/1.1" with Host, User-Agent and Connection: close
 * into @out (@size bytes, NUL-terminated): its length, or -1 if it did not
 * fit or @host, @path or a header value holds a control character. @path
 * is what follows HOST[:PORT] (begins with '/' or '?'; "" means "/").
 * @host:@port goes in Host: (the port left out when 443). @user_agent is
 * the User-Agent (e.g. "ShackBox", never a call sign). @accept, when not
 * NULL or "", adds an Accept: header. */
int https_get_build(char *out, int size, const char *host, uint16_t port, const char *path, const char *user_agent,
                    const char *accept);

/* The HTTP status code in the first @n bytes ("HTTP/1.x NNN ..."):
 * 100..599, or -1 (not that, or not enough bytes yet). */
int https_get_status(const char *in, int n);

/* Where the headers end and the body begins in the first @n bytes: the
 * offset just past the "\r\n\r\n", or -1 if the blank line has not arrived
 * yet. */
int https_get_body_offset(const char *in, int n);

/* The Content-Length the headers in the first @header_len bytes give
 * (case-insensitive), or -1 if there is none or it is not a plain number
 * (the body then runs to the close). A value over @max reads as @max. */
int32_t https_get_content_length(const char *in, int header_len, int32_t max);

#endif
