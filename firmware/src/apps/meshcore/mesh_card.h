/* The MESHCORE app's two files in \SHACKBOX\CONFIG (mesh_card.c), as text:
 *
 * MESH.TXT, the board's address: HOST=, PORT=, AUTO= (connect when the page
 * opens; OFF unless turned on). A bad value keeps its default.
 *
 * MESHMSG.TXT, the last messages, the oldest first: a message the radio read
 * has left the board, so this is its only copy. One a line:
 *   in,c1,-12,1798000001,the text      a channel's (its number), dB x 4 or -
 *   out,n0123456789ab,-,1798000002,the text      a node's (its key)
 * A line that does not read is passed over.
 *
 * Pure: mesh_ui.c reads and writes them through app/cfg_file.h. */
#ifndef MESH_CARD_H
#define MESH_CARD_H

#include "shackbox_mesh.h"

#define MESH_HOST_MAX 63                /* wifi/tcp_stream.h TCP_STREAM_HOST_MAX */
#define MESH_PORT_DEF 5000              /* MeshCore's own Wi-Fi builds; a board's builder may choose another */
#define MESH_CFG_MAX  256
#define MESH_LINE_MAX 200               /* the longest line, its end counted */
#define MESH_FILE_MAX (SBX_MESH_MESSAGES * MESH_LINE_MAX + 128)

struct mesh_cfg {
    char host[MESH_HOST_MAX + 1];       /* "" none: nothing connects */
    int port;
    int on_open;                        /* AUTO */
};

void mesh_cfg_default(struct mesh_cfg *c);
void mesh_cfg_parse(const char *text, int len, struct mesh_cfg *c);
int mesh_cfg_format(const struct mesh_cfg *c, char *out, int cap);      /* the length, 0 does not fit */
/* "192.168.1.50", "board.local:5000" as typed into @c: 1; 0 not an address (@c as it was) */
int mesh_cfg_address(struct mesh_cfg *c, const char *typed);

/* the messages of @work into @out (@cap, MESH_FILE_MAX holds all): the length */
int mesh_msgs_format(void *work, char *out, int cap);
/* ... and back: how many */
int mesh_msgs_parse(void *work, const char *text, int len);

#endif
