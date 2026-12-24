#ifndef KNOBBY_WEB_BRIDGE_H
#define KNOBBY_WEB_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WEB_BRIDGE_OFF     = 0,
    WEB_BRIDGE_ROUTER  = 1, /* Serving over existing Wi-Fi router LAN */
    WEB_BRIDGE_HOTSPOT = 2, /* Serving over offline Host SoftAP (Knobby-XXXX) */
} web_bridge_mode_t;

/* Host-only HTTP + Captive Portal bridge for phoneless players running the
 * embedded WASM Rotary Life Counter interface in their phone browser. */
bool knobby_web_bridge_start(void);
void knobby_web_bridge_stop(void);
void knobby_web_bridge_process(void);
bool knobby_web_bridge_is_active(void);
int  knobby_web_bridge_mode(void);        /* web_bridge_mode_t */
int  knobby_web_bridge_client_count(void);
void knobby_web_bridge_get_url(char *buf, size_t buf_sz);
void knobby_web_bridge_get_ssid(char *buf, size_t buf_sz);
void knobby_web_bridge_notify_change(void);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_WEB_BRIDGE_H */
