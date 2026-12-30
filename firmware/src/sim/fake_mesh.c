/* A stand-in for the library's MeshCore client (shackbox_mesh.h,
 * crates/meshcore) in the simulator, which links no Rust library and has no
 * network: a made-up board's channels, nodes and messages, so MESHCORE's
 * page has something to draw. The real one is tested in crates/meshcore and
 * tests/test_mesh.c. Every name is made up. */
#include <stdio.h>
#include <string.h>
#include "shackbox_mesh.h"

static int n_msgs = 4;
static uint32_t changes = 1;
static const struct sbx_mesh_node nodes[] = {
    { { 1, 1, 1, 1, 1, 1 }, SBX_MESH_PERSON, 0, 1766411900, 0, 0, "Anna" },
    { { 2, 2, 2, 2, 2, 2 }, SBX_MESH_REPEATER, 1, 1766410000, 41900000, -71900000, "Hill repeater" },
    { { 3, 3, 3, 3, 3, 3 }, SBX_MESH_ROOM, 1, 1766400000, 42300000, -71100000, "Club room with a long name here" },
    { { 4, 4, 4, 4, 4, 4 }, SBX_MESH_SENSOR, 0, 1766000000, 0, 0, "Weather" },
};
static const struct sbx_mesh_message msgs[] = {
    { 0, SBX_MESH_DIRECT, 1, 26, { 1, 1, 1, 1, 1, 1 }, { 0 }, 1766411900, "Hello from the hill" },
    { 1, 0, 0, 0, { 0 }, { 0 }, 1766411700, "Testing from the shack" },
    { 0, 0, 1, -30, { 0 }, { 0 }, 1766411000,
      "Bert: a long message, as long as a mesh carries them, so that it takes more than one line on the page and "
      "shows how it wraps, right to the end of it" },
    { 0, 1, 0, 0, { 0 }, { 0 }, 1766400000, "Carla: anyone on tonight?" },
};

uint32_t sbx_mesh_work_size(void) { return 64; }
int sbx_mesh_work_init(void *work, uint32_t size) { return 0; }
void sbx_mesh_work_done(void *work) { }
void sbx_mesh_connected(void *work, uint32_t now_ms, uint32_t unix_s) { }
void sbx_mesh_closed(void *work) { }
int sbx_mesh_poll(void *work, uint32_t now_ms, uint8_t *out, int cap) { return 0; }
void sbx_mesh_received(void *work, uint32_t now_ms, const uint8_t *data, int n) { }
int sbx_mesh_restore(void *work, const struct sbx_mesh_message *m) { return 0; }

int sbx_mesh_status(void *work, struct sbx_mesh_status *s)
{
    memset(s, 0, sizeof *s);
    s->channels = 3;
    s->nodes = sizeof nodes / sizeof nodes[0];
    s->messages = (uint16_t)n_msgs;
    s->khz = 910525;
    s->changes = changes;
    snprintf(s->name, sizeof s->name, "My board");
    return 0;
}

int sbx_mesh_channel(void *work, int i, char name[33])
{
    static const char *const names[] = { "Public", "#test", "" };

    if (i < 0 || i >= 3)
        return -1;
    snprintf(name, 33, "%s", names[i]);
    return 0;
}

int sbx_mesh_node(void *work, int i, struct sbx_mesh_node *out)
{
    if (i < 0 || i >= (int)(sizeof nodes / sizeof nodes[0]))
        return -1;
    *out = nodes[i];
    return 0;
}

int sbx_mesh_message(void *work, int i, struct sbx_mesh_message *out)
{
    if (i < 0 || i >= n_msgs)
        return -1;
    *out = msgs[i];
    return 0;
}

void sbx_mesh_clear(void *work)
{
    n_msgs = 0;
    changes++;
}

int sbx_mesh_send(void *work, uint8_t channel, const uint8_t key[6], const char *text, int n, uint32_t unix_s)
{
    return 0;                           /* never connected */
}
