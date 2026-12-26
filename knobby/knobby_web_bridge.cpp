/* Host Phone Join Bridge for Rotary Life Counter (ESP32-S3).
 *
 * Serves the embedded gzipped WASM Rotary Life Counter interface over local
 * HTTP so phoneless players can join an active ESP-NOW multiplayer table from
 * their phone browser with the exact round knob UI.
 *
 * Connection mode (Auto):
 *   1) If Host is already connected to a Wi-Fi router -> serve on LAN IP
 *      (http://<local-ip>/) while keeping ESP-NOW active on the router channel.
 *   2) If Host is offline -> open temporary open SoftAP "Knobby-XXXX" on
 *      channel 1 (WIFI_AP_STA) with DNS captive portal (http://192.168.4.1/)
 *      while keeping ESP-NOW active on channel 1.
 *
 * Zero external libraries: uses ESP32 Arduino Core built-in WebServer & DNSServer.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "knobby_web_bridge.h"
#include "knobby_web_assets.h"
#include "knobby_net.h"
#include "knobby_ota.h"
#include "knobby_scryfall.h"

extern "C" {
#include "src/core/net_sync.h"
#include "src/core/storage.h"
}

#define BRIDGE_MAGIC          0x4B574231u /* "KWB1" */
#define BRIDGE_MAX_CLIENTS    8
#define BRIDGE_CLIENT_TTL_MS  10000UL
#define BRIDGE_HOTSPOT_CH     1

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t seq;
    uint32_t session;
    uint16_t state_len;
    uint16_t names_len;
    uint16_t cmdrs_len;
    uint16_t flags;    /* bit0=host_started, bit1=hotspot */
    uint32_t reserved;
} bridge_snap_hdr_t;

typedef struct {
    uint32_t cid;
    uint32_t last_seen_ms;
} bridge_client_t;

static WebServer *bridge_server = NULL;
static DNSServer *bridge_dns    = NULL;
static bool       bridge_active = false;
static int        bridge_mode   = WEB_BRIDGE_OFF;
static uint32_t   bridge_seq    = 1;
static char       bridge_ssid[36] = "";
static char       bridge_url[48]  = "";
static bridge_client_t bridge_clients[BRIDGE_MAX_CLIENTS] = {};

static void bridge_touch_client(uint32_t cid)
{
    if (cid == 0) return;
    uint32_t now = millis();
    int free_idx = -1;
    int oldest_idx = 0;
    uint32_t oldest_age = 0;
    for (int i = 0; i < BRIDGE_MAX_CLIENTS; i++) {
        if (bridge_clients[i].cid == cid) {
            bridge_clients[i].last_seen_ms = now;
            return;
        }
        if (bridge_clients[i].cid == 0 || (now - bridge_clients[i].last_seen_ms) > BRIDGE_CLIENT_TTL_MS) {
            if (free_idx < 0) free_idx = i;
        } else {
            uint32_t age = now - bridge_clients[i].last_seen_ms;
            if (age >= oldest_age) {
                oldest_age = age;
                oldest_idx = i;
            }
        }
    }
    int slot = (free_idx >= 0) ? free_idx : oldest_idx;
    bridge_clients[slot].cid = cid;
    bridge_clients[slot].last_seen_ms = now;
}

static uint32_t parse_hex_u32(const String &s)
{
    if (s.length() == 0) return 0;
    return (uint32_t)strtoul(s.c_str(), NULL, 16);
}

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static size_t b64_decode(const char *src, size_t src_len, uint8_t *dst, size_t dst_cap)
{
    size_t out = 0;
    uint32_t buf = 0;
    int bits = 0;
    for (size_t i = 0; i < src_len; i++) {
        char c = src[i];
        if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        int v = b64_val(c);
        if (v < 0) continue;
        buf = (buf << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out < dst_cap) {
                dst[out++] = (uint8_t)((buf >> bits) & 0xFFu);
            }
        }
    }
    return out;
}

static void send_gzip_asset(const char *mime, const uint8_t *data, size_t len, bool cacheable)
{
    if (!bridge_server) return;
    bridge_server->sendHeader("Content-Encoding", "gzip");
    bridge_server->sendHeader("Cache-Control", cacheable ? "public, max-age=3600" : "no-cache");
    bridge_server->sendHeader("Connection", "close");
    bridge_server->send_P(200, mime, (const char *)data, len);
}

static void handle_root(void)
{
    send_gzip_asset("text/html; charset=utf-8", KNOBBY_WEB_INDEX_GZ, KNOBBY_WEB_INDEX_GZ_LEN, false);
}

static void handle_js(void)
{
    send_gzip_asset("application/javascript; charset=utf-8", KNOBBY_WEB_JS_GZ, KNOBBY_WEB_JS_GZ_LEN, true);
}

static void handle_wasm(void)
{
    send_gzip_asset("application/wasm", KNOBBY_WEB_WASM_GZ, KNOBBY_WEB_WASM_GZ_LEN, true);
}

static void handle_api_info(void)
{
    if (!bridge_server) return;
    uint32_t cid = parse_hex_u32(bridge_server->arg("cid"));
    if (cid != 0) bridge_touch_client(cid);

    char json[256];
    int code = net_sync_code();
    uint32_t sess = net_sync_session_id();
    int players = nvs_get_players_to_track();
    if (players < 2) players = 4;
    snprintf(json, sizeof(json),
             "{\"live\":true,\"code\":%d,\"session\":%u,\"players\":%d,"
             "\"mode\":\"%s\",\"ssid\":\"%s\",\"fw\":\"%s\",\"seq\":%u}",
             code >= 0 ? code : 0,
             (unsigned)sess,
             players,
             (bridge_mode == WEB_BRIDGE_HOTSPOT) ? "ap" : "sta",
             bridge_ssid,
             KNOBBY_FW_VERSION,
             (unsigned)bridge_seq);
    bridge_server->sendHeader("Cache-Control", "no-store");
    bridge_server->send(200, "application/json", json);
}

static void handle_api_sync_get(void)
{
    if (!bridge_server) return;
    uint32_t cid = parse_hex_u32(bridge_server->arg("cid"));
    if (cid != 0) bridge_touch_client(cid);

    uint32_t req_seq = (uint32_t)strtoul(bridge_server->arg("sv").c_str(), NULL, 10);
    if (req_seq != 0 && req_seq == bridge_seq) {
        bridge_server->sendHeader("Cache-Control", "no-store");
        bridge_server->send(204, "application/octet-stream", "");
        return;
    }

    bridge_snap_hdr_t hdr = {};
    net_sync_state_t st = {};
    net_sync_names_t nm = {};
    net_sync_commanders_t cm = {};

    net_sync_fill_state(&st);
    net_sync_fill_names(&nm);
    net_sync_fill_commanders(&cm);

    hdr.magic     = BRIDGE_MAGIC;
    hdr.seq       = bridge_seq;
    hdr.session   = net_sync_session_id();
    hdr.state_len = (uint16_t)sizeof(net_sync_state_t);
    hdr.names_len = (uint16_t)sizeof(net_sync_names_t);
    hdr.cmdrs_len = (uint16_t)sizeof(net_sync_commanders_t);
    hdr.flags     = (uint16_t)((net_sync_host_match_started() ? 1u : 0u) |
                               ((bridge_mode == WEB_BRIDGE_HOTSPOT) ? 2u : 0u));

    const size_t total = sizeof(hdr) + sizeof(st) + sizeof(nm) + sizeof(cm);
    uint8_t buf[sizeof(bridge_snap_hdr_t) + sizeof(net_sync_state_t) +
                sizeof(net_sync_names_t) + sizeof(net_sync_commanders_t)];
    size_t off = 0;
    memcpy(buf + off, &hdr, sizeof(hdr)); off += sizeof(hdr);
    memcpy(buf + off, &st,  sizeof(st));  off += sizeof(st);
    memcpy(buf + off, &nm,  sizeof(nm));  off += sizeof(nm);
    memcpy(buf + off, &cm,  sizeof(cm));

    bridge_server->sendHeader("Cache-Control", "no-store");
    bridge_server->send_P(200, "application/octet-stream", (const char *)buf, total);
}

static void handle_api_sync_post(void)
{
    if (!bridge_server) return;
    uint32_t cid = parse_hex_u32(bridge_server->arg("cid"));
    if (cid != 0) bridge_touch_client(cid);

    int pkt_type = bridge_server->arg("type").toInt();
    String body = bridge_server->arg("plain");
    if (body.length() == 0) {
        bridge_server->send(400, "text/plain", "empty");
        return;
    }

    uint8_t raw[256];
    size_t n = b64_decode(body.c_str(), body.length(), raw, sizeof(raw));

    if (pkt_type == 0 && n == sizeof(net_sync_state_t)) {
        net_sync_state_t st;
        memcpy(&st, raw, sizeof(st));
        net_sync_apply_state(&st, 0);
        bridge_seq++;
        net_sync_send_state();
        bridge_server->send(200, "text/plain", String(bridge_seq));
        return;
    }
    if (pkt_type == 2 && n == sizeof(net_sync_names_t)) {
        net_sync_names_t nm;
        memcpy(&nm, raw, sizeof(nm));
        net_sync_apply_names(&nm, 0);
        bridge_seq++;
        net_sync_send_names();
        bridge_server->send(200, "text/plain", String(bridge_seq));
        return;
    }
    if (pkt_type == 3 && n == sizeof(net_sync_commanders_t)) {
        net_sync_commanders_t cm;
        memcpy(&cm, raw, sizeof(cm));
        net_sync_apply_commanders(&cm, 0);
        bridge_seq++;
        net_sync_send_commanders();
        bridge_server->send(200, "text/plain", String(bridge_seq));
        return;
    }

    bridge_server->send(400, "text/plain", "bad_pkt");
}

static void handle_api_art(void)
{
    if (!bridge_server) return;
    String name = bridge_server->arg("name");
    if (name.length() == 0) {
        bridge_server->send(404, "text/plain", "no_name");
        return;
    }
    uint32_t h = knobby_art_hash(name.c_str());
    size_t jpg_len = 0;
    uint8_t *jpg = knobby_art_read_cached_jpeg(h, &jpg_len);
    if (jpg == NULL || jpg_len == 0) {
        if (jpg) knobby_art_free_buf(jpg);
        bridge_server->send(404, "text/plain", "miss");
        return;
    }
    bridge_server->sendHeader("Cache-Control", "public, max-age=86400");
    bridge_server->send_P(200, "image/jpeg", (const char *)jpg, jpg_len);
    knobby_art_free_buf(jpg);
}

static void handle_not_found(void)
{
    if (!bridge_server) return;
    if (bridge_mode == WEB_BRIDGE_HOTSPOT && bridge_url[0] != '\0') {
        bridge_server->sendHeader("Location", String(bridge_url) + "/", true);
        bridge_server->send(302, "text/plain", "Redirecting to Rotary Life Counter");
        return;
    }
    bridge_server->send(404, "text/plain", "Not Found");
}

bool knobby_web_bridge_start(void)
{
    if (bridge_active) return true;
    if (!net_sync_is_host()) return false;

    /* Avoid port 80 conflict with local push-OTA server if somehow open */
    if (knobby_ota_is_active()) {
        knobby_ota_stop();
    }

    memset(bridge_clients, 0, sizeof(bridge_clients));
    bridge_seq++;

    if (WiFi.status() == WL_CONNECTED) {
        /* Mode 1: Router LAN — keep STA + ESP-NOW on router's channel */
        WiFi.setSleep(false);
        WiFi.setTxPower(WIFI_POWER_19_5dBm);
        bridge_mode = WEB_BRIDGE_ROUTER;
        String ssid = WiFi.SSID();
        snprintf(bridge_ssid, sizeof(bridge_ssid), "%s", ssid.c_str());
        IPAddress ip = WiFi.localIP();
        snprintf(bridge_url, sizeof(bridge_url), "http://%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    } else {
        /* Mode 2: Offline Host Hotspot (WIFI_AP_STA) on Channel 1 */
        int code = net_sync_code();
        if (code < 0) code = 0;
        snprintf(bridge_ssid, sizeof(bridge_ssid), "Knobby-%04d", code);

        WiFi.mode(WIFI_AP_STA);
        WiFi.setSleep(false);
        WiFi.setTxPower(WIFI_POWER_19_5dBm);
        if (!WiFi.softAP(bridge_ssid, NULL, BRIDGE_HOTSPOT_CH, 0, 6)) {
            WiFi.mode(WIFI_STA);
            bridge_mode = WEB_BRIDGE_OFF;
            bridge_ssid[0] = '\0';
            bridge_url[0] = '\0';
            return false;
        }
        esp_wifi_set_channel(BRIDGE_HOTSPOT_CH, WIFI_SECOND_CHAN_NONE);
        IPAddress ip = WiFi.softAPIP();
        snprintf(bridge_url, sizeof(bridge_url), "http://%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        bridge_mode = WEB_BRIDGE_HOTSPOT;

        bridge_dns = new DNSServer();
        if (bridge_dns != NULL) {
            bridge_dns->setErrorReplyCode(DNSReplyCode::NoError);
            bridge_dns->start(53, "*", ip);
        }
    }

    bridge_server = new WebServer(80);
    if (bridge_server == NULL) {
        knobby_web_bridge_stop();
        return false;
    }

    bridge_server->on("/", HTTP_GET, handle_root);
    bridge_server->on("/index.html", HTTP_GET, handle_root);
    bridge_server->on("/knobby_web.js", HTTP_GET, handle_js);
    bridge_server->on("/knobby_web.wasm", HTTP_GET, handle_wasm);
    bridge_server->on("/api/info", HTTP_GET, handle_api_info);
    bridge_server->on("/api/sync", HTTP_GET, handle_api_sync_get);
    bridge_server->on("/api/sync", HTTP_POST, handle_api_sync_post);
    bridge_server->on("/api/art", HTTP_GET, handle_api_art);
    bridge_server->onNotFound(handle_not_found);
    bridge_server->begin();

    bridge_active = true;
    Serial.printf("[BRIDGE] Started (%s) at %s (SSID=%s)\n",
                  bridge_mode == WEB_BRIDGE_HOTSPOT ? "HOTSPOT" : "ROUTER",
                  bridge_url, bridge_ssid);
    return true;
}

void knobby_web_bridge_stop(void)
{
    if (bridge_server != NULL) {
        bridge_server->stop();
        delete bridge_server;
        bridge_server = NULL;
    }
    if (bridge_dns != NULL) {
        bridge_dns->stop();
        delete bridge_dns;
        bridge_dns = NULL;
    }
    if (bridge_mode == WEB_BRIDGE_HOTSPOT) {
        WiFi.softAPdisconnect(true);
        if (knobby_net_active()) {
            WiFi.mode(WIFI_STA);
            WiFi.setTxPower(WIFI_POWER_11dBm);
        }
    } else if (bridge_mode == WEB_BRIDGE_ROUTER && knobby_net_active()) {
        WiFi.setTxPower(WIFI_POWER_11dBm);
    }
    bridge_active = false;
    bridge_mode = WEB_BRIDGE_OFF;
    bridge_ssid[0] = '\0';
    bridge_url[0] = '\0';
    memset(bridge_clients, 0, sizeof(bridge_clients));
    Serial.println("[BRIDGE] Stopped");
}

void knobby_web_bridge_process(void)
{
    if (!bridge_active) return;
    if (bridge_dns != NULL) {
        bridge_dns->processNextRequest();
    }
    if (bridge_server != NULL) {
        bridge_server->handleClient();
    }
}

bool knobby_web_bridge_is_active(void)
{
    return bridge_active;
}

int knobby_web_bridge_mode(void)
{
    return bridge_mode;
}

int knobby_web_bridge_client_count(void)
{
    if (!bridge_active) return 0;
    uint32_t now = millis();
    int count = 0;
    for (int i = 0; i < BRIDGE_MAX_CLIENTS; i++) {
        if (bridge_clients[i].cid != 0 && (now - bridge_clients[i].last_seen_ms) <= BRIDGE_CLIENT_TTL_MS) {
            count++;
        }
    }
    return count;
}

void knobby_web_bridge_get_url(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    snprintf(buf, buf_sz, "%s", bridge_url);
}

void knobby_web_bridge_get_ssid(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    snprintf(buf, buf_sz, "%s", bridge_ssid);
}

void knobby_web_bridge_notify_change(void)
{
    bridge_seq++;
}
