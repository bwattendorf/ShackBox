/* The few names of the Wi-Fi chip's socket calls wifi/udp_peer.c uses, for
 * tests/test_udp_peer.c on the PC (the SDK's own header is not needed) */
#ifndef STUB_SIMPLELINK_H
#define STUB_SIMPLELINK_H

#include <stdint.h>

typedef int8_t _i8;
typedef int16_t _i16;
typedef int32_t _i32;
typedef uint16_t _u16;
typedef uint32_t _u32;
typedef uint16_t SlSocklen_t;
typedef struct { uint16_t sa_family; uint8_t sa_data[14]; } SlSockAddr_t;
typedef struct { uint16_t sin_family, sin_port; struct { uint32_t s_addr; } sin_addr; int8_t sin_zero[8]; } SlSockAddrIn_t;
typedef struct { _i32 NonBlockingEnabled; } SlSockNonblocking_t;

#define SL_AF_INET 2
#define SL_SOCK_DGRAM 2
#define SL_IPPROTO_UDP 17
#define SL_SOL_SOCKET 1
#define SL_SO_NONBLOCKING 24
#define SL_INADDR_ANY 0
#define SL_ERROR_BSD_EAGAIN (-11)
#define SL_ERROR_BSD_ENOBUFS (-105)
#define sl_Htons(x) ((uint16_t)(x))
#define sl_Htonl(x) ((uint32_t)(x))

_i16 sl_Socket(_i16 domain, _i16 type, _i16 protocol);
_i16 sl_Close(_i16 sd);
_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 n);
_i16 sl_SetSockOpt(_i16 sd, _i16 level, _i16 opt, const void *v, SlSocklen_t n);
_i16 sl_SendTo(_i16 sd, const void *p, _i16 n, _i16 flags, const SlSockAddr_t *to, SlSocklen_t tn);
_i16 sl_RecvFrom(_i16 sd, void *p, _i16 n, _i16 flags, SlSockAddr_t *from, SlSocklen_t *fn);
_i16 sl_NetAppDnsGetHostByName(_i8 *name, _u16 n, _u32 *ip, uint8_t family);

#endif
