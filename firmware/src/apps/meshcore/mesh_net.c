/* The MESHCORE app's link: see mesh_net.h */
#include "mesh_net.h"
#include "tcp_stream.h"

#define WORK_BYTES 32768                /* sbx_mesh_work_size, checked at build */
#define TURNS 8                         /* reads a step at most: the page stays alive */

static struct {
    _Alignas(8) uint8_t work[WORK_BYTES];
    int have_work;
    enum mesh_state state;
    int through;                        /* the library was told of the connection */
    const char *err;
} d;

int mesh_net_build(void)
{
    d.err = "";
    d.through = 0;
    d.have_work = sbx_mesh_work_size() <= WORK_BYTES && !sbx_mesh_work_init(d.work, WORK_BYTES);
    d.state = d.have_work ? MESH_OFF : MESH_NO_WORK;
    return d.have_work ? 0 : -1;
}

void *mesh_net_work(void)
{
    return d.have_work ? d.work : 0;
}

static void end(enum mesh_state why)
{
    tcp_stream_close();
    if (d.through)
        sbx_mesh_closed(d.work);
    d.through = 0;
    d.state = why;
}

void mesh_net_free(void)
{
    mesh_net_disconnect();
    if (d.have_work)
        sbx_mesh_work_done(d.work);
    d.have_work = 0;
}

void mesh_net_connect(const char *host, int port)
{
    if (!d.have_work || !host[0])
        return;
    end(MESH_OPENING);
    if (tcp_stream_open(host, (uint16_t)port, TCP_STREAM_PLAIN, 0)) {
        d.err = tcp_stream_name(tcp_stream_state(0));
        d.state = MESH_ERR;
    }
}

void mesh_net_disconnect(void)
{
    if (d.have_work)
        end(MESH_OFF);
}

enum mesh_state mesh_net_state(void)
{
    return d.state;
}

const char *mesh_net_err(void)
{
    return d.err;
}

void mesh_net_step(uint32_t ms, uint32_t unix_s)
{
    static uint8_t buf[512];
    struct sbx_mesh_status s;
    enum tcp_stream_state t;
    int n, got = 0;

    if (d.state != MESH_OPENING && d.state != MESH_UP)
        return;
    t = tcp_stream_state(0);
    if (t == TCPS_OPENING)
        return;
    if (t != TCPS_OPEN && t != TCPS_CLOSED) {
        d.err = tcp_stream_name(t);
        end(t == TCPS_IDLE ? MESH_OFF : MESH_ERR);
        return;
    }
    if (!d.through) {
        if (t == TCPS_CLOSED) {
            end(MESH_CLOSED);
            return;
        }
        d.through = 1;
        sbx_mesh_connected(d.work, ms, unix_s);
    }
    for (int i = 0; i < TURNS && (got = tcp_stream_read(buf, (int)sizeof buf)) > 0; i++)
        sbx_mesh_received(d.work, ms, buf, got);
    n = t == TCPS_OPEN ? sbx_mesh_poll(d.work, ms, buf, (int)sizeof buf) : 0;
    if (n > 0 && tcp_stream_write(buf, n) != n) {       /* half a frame would garble the next */
        d.err = "send buffer full";
        end(MESH_ERR);
        return;
    }
    sbx_mesh_status(d.work, &s);
    if (s.link == SBX_MESH_NO_ANSWER)
        end(MESH_NO_ANSWER);
    else if (s.link == SBX_MESH_NOT_MESHCORE)
        end(MESH_NOT_IT);
    else if (t == TCPS_CLOSED && got <= 0)      /* what came before it is read */
        end(MESH_CLOSED);
    else if (s.link == SBX_MESH_READY)
        d.state = MESH_UP;
}
