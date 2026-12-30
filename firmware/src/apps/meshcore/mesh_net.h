/* The MESHCORE app's link to the operator's own LoRa board (mesh_net.c):
 * one plain TCP connection on the local network (wifi/tcp_stream.h), its
 * bytes to and from the library (shackbox_mesh.h). Nothing connects by
 * itself but once when the page opens, if the operator set AUTO. Nothing is
 * tried again by itself: the board serves one connection, and a phone that
 * took it must not be fought for it. The GUI task alone. */
#ifndef MESH_NET_H
#define MESH_NET_H

#include <stdint.h>
#include "shackbox_mesh.h"

enum mesh_state {
    MESH_OFF,
    MESH_OPENING,                       /* the connection, then the board's name, channels and nodes */
    MESH_UP,
    MESH_CLOSED,                        /* the board closed it (another program took its place) */
    MESH_ERR,                           /* mesh_net_err */
    MESH_NO_ANSWER,                     /* connected, and no answer */
    MESH_NOT_IT,                        /* something answers that is no MeshCore board */
    MESH_NO_WORK,                       /* no room for the library's state */
};

int mesh_net_build(void);               /* 0; -1 no room */
void mesh_net_free(void);
void *mesh_net_work(void);              /* the library's state, 0 none */
void mesh_net_connect(const char *host, int port);
void mesh_net_disconnect(void);
/* often: @ms the task's clock, @unix_s the time, 0 unknown */
void mesh_net_step(uint32_t ms, uint32_t unix_s);
enum mesh_state mesh_net_state(void);
const char *mesh_net_err(void);         /* tcp_stream's reason */

#endif
