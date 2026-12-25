/* Host check of the MQTT subscriber C interface and the who-heard-me MQTT
 * spot parser, driven the way the firmware's Wi-Fi task would (no network:
 * the broker's bytes below are built by hand; nothing is sent anywhere).
 * W1BAW is the call we subscribe for; K1ABC and the grids are invented.
 *   make -C crates/shackbox-ffi/c test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_mqtt.h"
#include "shackbox_heard.h"

#define FAIL(...) do { printf("FAIL mqtt: " __VA_ARGS__); printf("\n"); return 1; } while (0)

/* The callback stashes the last PUBLISH and runs the spot parser on it. */
struct cbctx {
    int calls;
    int spots;
    char topic[128];
    char payload[256];
};

static void on_publish(void *vctx, const uint8_t *topic, uint32_t tlen,
                       const uint8_t *payload, uint32_t plen)
{
    struct cbctx *c = (struct cbctx *)vctx;
    c->calls++;
    uint32_t tn = tlen < sizeof c->topic - 1 ? tlen : (uint32_t)(sizeof c->topic - 1);
    memcpy(c->topic, topic, tn);
    c->topic[tn] = 0;
    uint32_t pn = plen < sizeof c->payload - 1 ? plen : (uint32_t)(sizeof c->payload - 1);
    memcpy(c->payload, payload, pn);
    c->payload[pn] = 0;
    /* Parse the spot straight out of the MQTT message. */
    sbx_heard_spot sp[4];
    int m = sbx_heard_parse_mqtt(topic, tlen, payload, plen,
                                 42375000, -71050000, 1766413000, 0, sp, 4);
    if (m > 0) {
        c->spots += m;
    }
}

/* Encode an MQTT remaining-length variable byte integer at out; returns
 * the number of bytes written (1..4). */
static uint32_t put_varint(uint8_t *out, uint32_t v)
{
    uint32_t i = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7F);
        v >>= 7;
        if (v) b |= 0x80;
        out[i++] = b;
    } while (v);
    return i;
}

/* A PUBLISH packet (QoS 0) for topic+payload, any remaining length. */
static uint32_t build_publish(uint8_t *out, const char *topic, const char *payload)
{
    uint32_t tl = (uint32_t)strlen(topic);
    uint32_t pl = (uint32_t)strlen(payload);
    uint32_t body = 2 + tl + pl;
    out[0] = 0x30;              /* PUBLISH, QoS 0, no retain */
    uint32_t vn = put_varint(out + 1, body);
    uint32_t at = 1 + vn;
    out[at] = (uint8_t)(tl >> 8);
    out[at + 1] = (uint8_t)(tl & 0xFF);
    memcpy(out + at + 2, topic, tl);
    memcpy(out + at + 2 + tl, payload, pl);
    return at + body;
}

int main(void)
{
    /* Before init there is no client. */
    if (sbx_mqtt_is_ready() != 0) FAIL("ready before init");
    if (sbx_mqtt_is_connected() != 0) FAIL("connected before init");

    /* The broker name and ports. */
    if (strcmp(sbx_mqtt_pskr_host(), "mqtt.pskreporter.info")) FAIL("host");
    if (sbx_mqtt_pskr_port_tcp() != 1883) FAIL("tcp port");
    if (sbx_mqtt_pskr_port_tls() != 1884) FAIL("tls port");

    /* Build the topic filter for our call. */
    uint8_t topic[80];
    int tn = sbx_heard_mqtt_topic((const uint8_t *)"w1baw", 5, topic, sizeof topic);
    if (tn <= 0) FAIL("topic %d", tn);
    topic[tn] = 0;
    if (strcmp((char *)topic, "pskr/filter/v2/+/+/W1BAW/#")) FAIL("topic text: %s", topic);
    /* A bad call and a too-small buffer are told apart. */
    if (sbx_heard_mqtt_topic((const uint8_t *)"not a call!", 11, topic, sizeof topic)
        != SBX_HEARD_BAD_CALL) FAIL("bad call not refused");
    uint8_t tiny[8];
    if (sbx_heard_mqtt_topic((const uint8_t *)"W1BAW", 5, tiny, sizeof tiny)
        != SBX_HEARD_TOO_SMALL) FAIL("small topic buf");

    /* Init the subscriber, then drive the handshake to READY. */
    if (sbx_mqtt_init("ShackBox-W1BAW", (const char *)topic, 60, 0x1234) != 0)
        FAIL("init");
    /* A too-long client id is refused, nothing silently truncated. */
    char longid[200];
    memset(longid, 'A', sizeof longid - 1);
    longid[sizeof longid - 1] = 0;
    if (sbx_mqtt_init(longid, (const char *)topic, 60, 1) != SBX_MQTT_BAD_STR)
        FAIL("long id accepted");
    /* Re-init with the real values (the long-id attempt changed nothing it
     * kept, but re-init to be sure of a clean start). */
    if (sbx_mqtt_init("ShackBox-W1BAW", (const char *)topic, 60, 0x1234) != 0)
        FAIL("re-init");

    uint32_t now = 1000;
    if (sbx_mqtt_start(now) != 0) FAIL("start");

    uint8_t out[512];
    uint32_t arg = 0;

    /* First service: open the socket. */
    if (sbx_mqtt_service(now, out, sizeof out, &arg) != SBX_MQTT_OPEN) FAIL("expected OPEN");
    if (sbx_mqtt_socket_opened(now) != 0) FAIL("socket_opened");
    if (sbx_mqtt_is_connected() != 1) FAIL("not connected after open");

    /* Next: send CONNECT. */
    if (sbx_mqtt_service(now, out, sizeof out, &arg) != SBX_MQTT_SEND) FAIL("expected CONNECT send");
    if (arg < 2 || out[0] >> 4 != 1) FAIL("not a CONNECT packet (%u, 0x%02x)", arg, out[0]);

    /* The broker's CONNACK (accepted). */
    uint8_t connack[4] = { 0x20, 0x02, 0x00, 0x00 };
    struct cbctx ctx = {0};
    int used = sbx_mqtt_received(now, connack, 4, on_publish, &ctx);
    if (used != 4) FAIL("connack consumed %d", used);

    /* Next: send SUBSCRIBE; read the packet id from it (bytes 2..3). */
    if (sbx_mqtt_service(now, out, sizeof out, &arg) != SBX_MQTT_SEND) FAIL("expected SUBSCRIBE send");
    if (out[0] != 0x82) FAIL("not a SUBSCRIBE (0x%02x)", out[0]);
    uint16_t pid = (uint16_t)((out[2] << 8) | out[3]);

    /* The broker's SUBACK (granted QoS 0). */
    uint8_t suback[5] = { 0x90, 0x03, (uint8_t)(pid >> 8), (uint8_t)(pid & 0xFF), 0x00 };
    used = sbx_mqtt_received(now, suback, 5, on_publish, &ctx);
    if (used != 5) FAIL("suback consumed %d", used);
    if (sbx_mqtt_is_ready() != 1) FAIL("not ready after suback");

    /* A PUBLISH carrying a made-up who-heard-me spot: the callback fires
     * and the spot parser reads one spot out of it. */
    const char *ptopic = "pskr/filter/v2/20m/FT8/W1BAW/K1ABC";
    const char *ppay =
        "{\"sq\":12345678,\"f\":14075528,\"md\":\"FT8\",\"rp\":-7,\"t\":1766412100,"
        "\"t_tx\":1766412000,\"sc\":\"W1BAW\",\"sl\":\"FN42\",\"rc\":\"K1ABC\","
        "\"rl\":\"FN31\",\"sa\":108,\"ra\":291,\"b\":\"20m\"}";
    uint8_t pkt[512];
    uint32_t pn = build_publish(pkt, ptopic, ppay);
    used = sbx_mqtt_received(now, pkt, pn, on_publish, &ctx);
    if (used != (int)pn) FAIL("publish consumed %d of %u", used, pn);
    if (ctx.calls != 1) FAIL("callback fired %d times", ctx.calls);
    if (strcmp(ctx.topic, ptopic)) FAIL("callback topic: %s", ctx.topic);
    if (ctx.spots != 1) FAIL("parser placed %d spots", ctx.spots);

    /* Two packets back to back are both consumed (PINGRESP then a second
     * PUBLISH). */
    uint8_t stream[600];
    stream[0] = 0xD0; stream[1] = 0x00;         /* PINGRESP */
    uint32_t sn = 2 + build_publish(stream + 2, ptopic, ppay);
    ctx.calls = 0;
    used = sbx_mqtt_received(now, stream, sn, on_publish, &ctx);
    if (used != (int)sn) FAIL("stream consumed %d of %u", used, sn);
    if (ctx.calls != 1) FAIL("second publish callback %d", ctx.calls);

    /* A partial packet consumes nothing and asks for more (no error). */
    used = sbx_mqtt_received(now, pkt, 3, on_publish, &ctx);
    if (used != 0) FAIL("partial consumed %d", used);

    /* A packet type a subscriber must never see (a server CONNECT) is a
     * stream error: the firmware closes the socket. */
    uint8_t bad[4] = { 0x10, 0x02, 0x00, 0x00 };
    used = sbx_mqtt_received(now, bad, 4, on_publish, &ctx);
    if (used != SBX_MQTT_STREAM_ERR) FAIL("bad packet not a stream error (%d)", used);

    /* NULL arguments are refused, not crashed. */
    if (sbx_mqtt_service(now, NULL, 0, &arg) != SBX_MQTT_BAD_ARG) FAIL("null out");
    if (sbx_mqtt_received(now, NULL, 0, on_publish, &ctx) != SBX_MQTT_BAD_ARG) FAIL("null buf");

    /* The who-heard-me MQTT parser on garbage: no crash, no spots. */
    sbx_heard_spot sp[4];
    int m = sbx_heard_parse_mqtt((const uint8_t *)"\x00\xff junk", 8,
                                 (const uint8_t *)"not json", 8,
                                 0, 0, 0, 0, sp, 4);
    if (m < 0) FAIL("garbage spot error %d", m);
    if (m != 0) FAIL("garbage made %d spots", m);
    /* Empty topic and payload (NULL, length 0) are read as empty, not an
     * error. */
    m = sbx_heard_parse_mqtt(NULL, 0, NULL, 0, 0, 0, 0, 0, sp, 4);
    if (m < 0) FAIL("empty spot error %d", m);

    printf("ok mqtt\n");
    return 0;
}
