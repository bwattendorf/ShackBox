/* MQTT subscriber for ShackBox (shackbox-modes, crates/mqtt and
 * crates/shackbox-ffi/src/mqtt_if.rs): subscribe to PSKReporter's broker
 * (mqtt.pskreporter.info) to be told who heard our call.
 *
 * NO NETWORK CODE. The firmware owns the socket (TCP, or TLS on port
 * 1884). This is the protocol state machine only. One subscriber, a static
 * driven from the Wi-Fi task. Integers and pointers only; no float crosses
 * this interface.
 *
 * Typical loop (the firmware's Wi-Fi task):
 *   sbx_mqtt_init("ShackBox-W1BAW", topic, 60, seed);  // topic from
 *                                                      // sbx_heard_mqtt_topic
 *   sbx_mqtt_start(now);
 *   // then, each pass:
 *   uint32_t arg; uint8_t out[512];
 *   int a = sbx_mqtt_service(now, out, sizeof out, &arg);
 *   switch (a) {
 *     case SBX_MQTT_OPEN:  open_socket(); sbx_mqtt_socket_opened(now); break;
 *     case SBX_MQTT_SEND:  write(out, arg); break;
 *     case SBX_MQTT_CLOSE: close_socket(); sbx_mqtt_socket_closed(now); break;
 *     case SBX_MQTT_WAIT:  wait up to arg seconds; break;
 *   }
 *   // when bytes arrive:
 *   int used = sbx_mqtt_received(now, in, in_len, on_publish, ctx);
 *   if (used < 0) { close_socket(); sbx_mqtt_socket_closed(now); }
 */
#ifndef SHACKBOX_MQTT_H
#define SHACKBOX_MQTT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Errors (negative returns). */
#define SBX_MQTT_BAD_ARG    (-1)
#define SBX_MQTT_BAD_STR    (-2)  /* id/topic not UTF-8 or too long          */
#define SBX_MQTT_NO_CLIENT  (-3)  /* sbx_mqtt_init not called yet            */
#define SBX_MQTT_STREAM_ERR (-4)  /* malformed stream: close the socket      */

/* sbx_mqtt_service actions (the return value, also written to *out_arg). */
#define SBX_MQTT_OPEN  0  /* open the socket, then sbx_mqtt_socket_opened   */
#define SBX_MQTT_SEND  1  /* write out[0..*out_arg) to the socket           */
#define SBX_MQTT_CLOSE 2  /* close the socket, then sbx_mqtt_socket_closed  */
#define SBX_MQTT_WAIT  3  /* nothing to do for up to *out_arg seconds       */

/* The broker (the firmware opens the socket; nothing here connects). */
const char *sbx_mqtt_pskr_host(void);     /* "mqtt.pskreporter.info" */
uint16_t    sbx_mqtt_pskr_port_tcp(void); /* 1883 */
uint16_t    sbx_mqtt_pskr_port_tls(void); /* 1884 */

/* The longest client id / topic the static buffers hold. */
uint32_t sbx_mqtt_max_id(void);
uint32_t sbx_mqtt_max_topic(void);

/* Create or replace the subscriber for `topic`, announcing `client_id`
 * (may be NULL/"" for an empty id), keeping alive every keep_alive_s
 * seconds (clamped up to the protocol minimum). The strings are copied
 * into this module's buffers. Returns 0 or a negative error. */
int32_t sbx_mqtt_init(const char *client_id, const char *topic,
                      uint16_t keep_alive_s, uint32_t seed);

/* Begin the first connection attempt (allowed at once). */
int32_t sbx_mqtt_start(uint32_t now_s);

/* The firmware opened / closed the socket. */
int32_t sbx_mqtt_socket_opened(uint32_t now_s);
int32_t sbx_mqtt_socket_closed(uint32_t now_s);

/* What to do next (an SBX_MQTT_* action); *out_arg gets the send length,
 * the wait seconds, or 0. */
int32_t sbx_mqtt_service(uint32_t now_s, uint8_t *out, uint32_t out_cap,
                         uint32_t *out_arg);

/* A callback for each application message (PUBLISH). The topic and payload
 * point into the parser's buffer for the call only; copy what you keep. */
typedef void (*sbx_mqtt_publish_cb)(void *ctx,
                                    const uint8_t *topic, uint32_t topic_len,
                                    const uint8_t *payload, uint32_t payload_len);

/* Feed received bytes. Returns the number consumed (keep the rest), or a
 * negative error (SBX_MQTT_STREAM_ERR = close the socket). */
int32_t sbx_mqtt_received(uint32_t now_s, const uint8_t *buf, uint32_t len,
                          sbx_mqtt_publish_cb cb, void *ctx);

/* 1 once subscribed (messages flowing); 1 while a socket should be open. */
int32_t sbx_mqtt_is_ready(void);
int32_t sbx_mqtt_is_connected(void);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_MQTT_H */
