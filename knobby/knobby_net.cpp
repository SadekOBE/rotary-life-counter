/* Table Sync v2: broadcasts full game-state snapshots, turns, clocks,
   roulette, seat claims, commander rosters, and on-the-fly SPIFFS JPEG
   commander art chunks over ESP-NOW. */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "knobby_net.h"
#include "knobby_scryfall.h"
#include "knobby_ota.h"
#include "knobby_web_bridge.h"

extern "C" {
#include "src/core/net_sync.h"
}

#define KNOBBY_NET_MAGIC            0x4B4E4259u /* "KNBY" */
#define KNOBBY_NET_VERSION          2
#define KNOBBY_NET_BEACON_MS        12000UL
#define KNOBBY_NET_PAIR_WINDOW_MS   90000UL
#define KNOBBY_NET_INVITE_PERIOD_MS 1000UL
#define KNOBBY_NET_PING_PERIOD_MS   250UL
#define KNOBBY_NET_SLOW_INVITE_MS   1500UL
#define KNOBBY_NET_JOIN_HOP_MS      360UL
#define KNOBBY_NET_REPLY_MIN_MS     200UL
#define KNOBBY_ART_CHUNK_INTERVAL_MS 10UL
#define KNOBBY_ART_RETRY_MS          2200UL
#define KNOBBY_ART_MAX_RETRIES       6
#define KNOBBY_ART_MAX_TRANSFER_BYTES (256U * 1024U)

enum {
    KNOBBY_PKT_STATE      = 0,
    KNOBBY_PKT_INVITE     = 1,
    KNOBBY_PKT_NAMES      = 2,
    KNOBBY_PKT_COMMANDERS = 3,
    KNOBBY_PKT_ART_REQ    = 4,
    KNOBBY_PKT_ART_CHUNK  = 5,
};

typedef union {
    net_sync_state_t      state;
    net_sync_names_t      names;
    net_sync_commanders_t commanders;
    net_sync_art_req_t    art_req;
    net_sync_art_chunk_t  art_chunk;
} knobby_net_body_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t  version;
    uint8_t  type;
    uint16_t reserved;
    uint32_t session;
    knobby_net_body_t body;
} knobby_net_packet_t;

static_assert(offsetof(knobby_net_packet_t, magic) == 0 &&
              offsetof(knobby_net_packet_t, version) == 4 &&
              offsetof(knobby_net_packet_t, type) == 5,
              "6-byte prelude is frozen");
static_assert(sizeof(knobby_net_packet_t) <= 250,
              "ESP-NOW v1 packet must fit within 250 bytes");

#define KNOBBY_NET_HDR_LEN        offsetof(knobby_net_packet_t, body)
#define KNOBBY_NET_STATE_LEN      (KNOBBY_NET_HDR_LEN + sizeof(net_sync_state_t))
#define KNOBBY_NET_NAMES_LEN      (KNOBBY_NET_HDR_LEN + sizeof(net_sync_names_t))
#define KNOBBY_NET_COMMANDERS_LEN (KNOBBY_NET_HDR_LEN + sizeof(net_sync_commanders_t))
#define KNOBBY_NET_ART_REQ_LEN    (KNOBBY_NET_HDR_LEN + sizeof(net_sync_art_req_t))
#define KNOBBY_NET_ART_CHUNK_LEN  (KNOBBY_NET_HDR_LEN + sizeof(net_sync_art_chunk_t))

typedef struct {
    uint8_t type;
    uint8_t wins_ties;
    uint32_t session;
    knobby_net_body_t body;
} knobby_net_rx_t;

static const uint8_t broadcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static QueueHandle_t rx_queue = NULL;
static uint8_t my_mac[6] = {0};
static uint32_t last_tx_ms = 0;
static uint32_t last_reply_ms = 0;
static uint32_t last_invite_ms = 0;
static uint32_t last_ping_ms = 0;
static uint32_t pair_window_end_ms = 0;
static uint32_t join_last_hop_ms = 0;
static uint8_t  join_hop_idx = 0;
static const uint8_t join_channels[13] = {1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13};

static volatile bool     net_active  = false;
static volatile int      sync_status = NET_SYNC_OFF;
static volatile uint32_t session_id  = 0;
static bool              is_host_flag = false;
static int               local_seat_idx = -1;
static uint8_t           table_seat_claims = 0;

/* ---------- Non-blocking ESP-NOW JPEG Art TX / RX state (PSRAM) ---------- */
typedef struct {
    bool     active;
    uint8_t  seat;
    uint32_t art_hash;
    uint8_t *buf;
    size_t   total_bytes;
    uint16_t total_chunks;
    uint16_t next_chunk;
    uint32_t last_send_ms;
} art_tx_state_t;

typedef struct {
    bool     queued;
    uint8_t  seat;
    uint32_t art_hash;
} art_tx_req_t;

typedef struct {
    bool     active;
    uint8_t  seat;
    uint32_t art_hash;
    char     card_name[NET_SYNC_CMDR_LEN];
    uint8_t *buf;
    size_t   total_bytes;
    uint16_t total_chunks;
    uint16_t received_chunks;
    uint8_t  seen_bits[256]; /* up to 2048 chunks (~393 KB) */
    uint32_t last_rx_ms;
} art_rx_state_t;

typedef struct {
    bool     needed;
    uint32_t art_hash;
    char     card_name[NET_SYNC_CMDR_LEN];
    uint8_t  retries;
} art_want_t;

static art_tx_state_t art_tx = {};
static art_tx_req_t   art_tx_q[NET_SYNC_MAX_PLAYERS] = {};
static art_rx_state_t art_rx = {};
static art_want_t     art_want[NET_SYNC_MAX_PLAYERS] = {};

static void art_tx_reset(void)
{
    if (art_tx.buf != NULL) {
        knobby_art_free_buf(art_tx.buf);
        art_tx.buf = NULL;
    }
    memset(&art_tx, 0, sizeof(art_tx));
}

static void art_rx_reset(void)
{
    if (art_rx.buf != NULL) {
        heap_caps_free(art_rx.buf);
        art_rx.buf = NULL;
    }
    memset(&art_rx, 0, sizeof(art_rx));
}

static void art_clear_all_queues(void)
{
    art_tx_reset();
    art_rx_reset();
    memset(art_tx_q, 0, sizeof(art_tx_q));
    memset(art_want, 0, sizeof(art_want));
}

static void art_tx_start_now(uint8_t seat, uint32_t art_hash)
{
    size_t len = 0;
    uint8_t *jpg = knobby_art_read_cached_jpeg(art_hash, &len);
    if (!jpg || len < 16 || len > KNOBBY_ART_MAX_TRANSFER_BYTES) {
        if (jpg) knobby_art_free_buf(jpg);
        return;
    }
    art_tx_reset();
    art_tx.active = true;
    art_tx.seat = seat;
    art_tx.art_hash = art_hash;
    art_tx.buf = jpg;
    art_tx.total_bytes = len;
    art_tx.total_chunks = (uint16_t)((len + NET_SYNC_ART_CHUNK - 1U) / NET_SYNC_ART_CHUNK);
    art_tx.next_chunk = 0;
    art_tx.last_send_ms = 0;
    Serial.printf("[NET] Streaming art 0x%08lx for seat %u (%u bytes, %u chunks)\n",
                  (unsigned long)art_hash, (unsigned)seat,
                  (unsigned)len, (unsigned)art_tx.total_chunks);
}

static void art_tx_begin(uint8_t seat, uint32_t art_hash)
{
    if (seat >= NET_SYNC_MAX_PLAYERS || art_hash == 0) return;
    if (art_tx.active && art_tx.art_hash == art_hash && art_tx.seat == seat) return;
    if (!art_tx.active) {
        art_tx_start_now(seat, art_hash);
        return;
    }
    /* Queue for streaming right after the current seat finishes */
    art_tx_q[seat].queued = true;
    art_tx_q[seat].seat = seat;
    art_tx_q[seat].art_hash = art_hash;
}

static void art_tx_step(uint32_t now)
{
    if (!net_active || session_id == 0) return;

    if (!art_tx.active) {
        for (int s = 0; s < NET_SYNC_MAX_PLAYERS; s++) {
            if (art_tx_q[s].queued) {
                uint8_t seat = art_tx_q[s].seat;
                uint32_t h = art_tx_q[s].art_hash;
                art_tx_q[s].queued = false;
                art_tx_start_now(seat, h);
                if (art_tx.active) break;
            }
        }
        if (!art_tx.active) return;
    }

    if (art_tx.last_send_ms != 0 && (now - art_tx.last_send_ms) < KNOBBY_ART_CHUNK_INTERVAL_MS) {
        return;
    }
    if (art_tx.next_chunk >= art_tx.total_chunks) {
        art_tx_reset();
        return;
    }

    knobby_net_packet_t pkt = {};
    pkt.magic   = KNOBBY_NET_MAGIC;
    pkt.version = KNOBBY_NET_VERSION;
    pkt.type    = KNOBBY_PKT_ART_CHUNK;
    pkt.session = session_id;

    size_t offset = (size_t)art_tx.next_chunk * NET_SYNC_ART_CHUNK;
    size_t rem = (offset < art_tx.total_bytes) ? (art_tx.total_bytes - offset) : 0;
    uint8_t chunk_len = (rem > NET_SYNC_ART_CHUNK) ? NET_SYNC_ART_CHUNK : (uint8_t)rem;

    net_sync_art_chunk_t *c = &pkt.body.art_chunk;
    c->seat         = art_tx.seat;
    c->data_len     = chunk_len;
    c->chunk_idx    = art_tx.next_chunk;
    c->total_chunks = art_tx.total_chunks;
    c->art_hash     = art_tx.art_hash;
    c->total_bytes  = (uint32_t)art_tx.total_bytes;
    if (chunk_len > 0) {
        memcpy(c->data, art_tx.buf + offset, chunk_len);
    }

    if (esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_ART_CHUNK_LEN) == ESP_OK) {
        art_tx.next_chunk++;
        art_tx.last_send_ms = now;
        if (art_tx.next_chunk >= art_tx.total_chunks) {
            art_tx_reset();
        }
    }
}

static void art_send_req_pkt(uint8_t seat, uint32_t h, const char *card_name)
{
    if (!net_active || session_id == 0) return;
    knobby_net_packet_t pkt = {};
    pkt.magic   = KNOBBY_NET_MAGIC;
    pkt.version = KNOBBY_NET_VERSION;
    pkt.type    = KNOBBY_PKT_ART_REQ;
    pkt.session = session_id;
    pkt.body.art_req.seat = seat;
    pkt.body.art_req.art_hash = h;
    snprintf(pkt.body.art_req.card_name, sizeof(pkt.body.art_req.card_name), "%s", card_name);
    esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_ART_REQ_LEN);
    Serial.printf("[NET] Requested art '%s' (0x%08lx) for seat %u\n",
                  card_name, (unsigned long)h, (unsigned)seat);
}

static void art_rx_step(uint32_t now)
{
    if (!net_active || session_id == 0) return;

    if (art_rx.active) {
        if (art_rx.last_rx_ms != 0 && (now - art_rx.last_rx_ms) >= KNOBBY_ART_RETRY_MS) {
            uint8_t s = art_rx.seat;
            if (s < NET_SYNC_MAX_PLAYERS && art_want[s].needed &&
                art_want[s].art_hash == art_rx.art_hash &&
                art_want[s].retries < KNOBBY_ART_MAX_RETRIES) {
                art_want[s].retries++;
                art_rx.last_rx_ms = now;
                art_send_req_pkt(s, art_want[s].art_hash, art_want[s].card_name);
            } else {
                if (s < NET_SYNC_MAX_PLAYERS && art_want[s].art_hash == art_rx.art_hash) {
                    art_want[s].needed = false;
                }
                art_rx_reset();
            }
        }
        return;
    }

    for (int s = 0; s < NET_SYNC_MAX_PLAYERS; s++) {
        if (art_want[s].needed) {
            art_rx_reset();
            art_rx.active = true;
            art_rx.seat = (uint8_t)s;
            art_rx.art_hash = art_want[s].art_hash;
            snprintf(art_rx.card_name, sizeof(art_rx.card_name), "%s", art_want[s].card_name);
            art_rx.last_rx_ms = now;
            art_send_req_pkt((uint8_t)s, art_want[s].art_hash, art_want[s].card_name);
            return;
        }
    }
}

static void art_rx_handle_chunk(const net_sync_art_chunk_t *c)
{
    if (!c || c->seat >= NET_SYNC_MAX_PLAYERS) return;
    if (c->total_bytes < 16 || c->total_bytes > KNOBBY_ART_MAX_TRANSFER_BYTES) return;
    if (c->total_chunks == 0 || c->total_chunks > 2048 || c->chunk_idx >= c->total_chunks) return;
    if (c->data_len == 0 || c->data_len > NET_SYNC_ART_CHUNK) return;

    /* Opportunistically latch onto any broadcast stream for a seat we need! */
    if (!art_rx.active || art_rx.art_hash != c->art_hash || art_rx.seat != c->seat) {
        if (art_want[c->seat].needed && art_want[c->seat].art_hash == c->art_hash &&
            (!art_rx.active || art_rx.received_chunks == 0)) {
            art_rx_reset();
            art_rx.active = true;
            art_rx.seat = c->seat;
            art_rx.art_hash = c->art_hash;
            snprintf(art_rx.card_name, sizeof(art_rx.card_name), "%s", art_want[c->seat].card_name);
            art_rx.last_rx_ms = millis();
        } else {
            return;
        }
    }

    if (art_rx.buf == NULL) {
        art_rx.buf = (uint8_t *)heap_caps_malloc(c->total_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (art_rx.buf == NULL) {
            art_rx_reset();
            return;
        }
        art_rx.total_bytes = c->total_bytes;
        art_rx.total_chunks = c->total_chunks;
        art_rx.received_chunks = 0;
        memset(art_rx.seen_bits, 0, sizeof(art_rx.seen_bits));
    }

    if (art_rx.total_bytes != c->total_bytes || art_rx.total_chunks != c->total_chunks) {
        return;
    }

    size_t offset = (size_t)c->chunk_idx * NET_SYNC_ART_CHUNK;
    if (offset + c->data_len > art_rx.total_bytes) return;

    uint16_t byte_i = c->chunk_idx >> 3;
    uint8_t  bit_m  = (uint8_t)(1u << (c->chunk_idx & 7u));
    if ((art_rx.seen_bits[byte_i] & bit_m) == 0) {
        memcpy(art_rx.buf + offset, c->data, c->data_len);
        art_rx.seen_bits[byte_i] |= bit_m;
        art_rx.received_chunks++;
    }
    art_rx.last_rx_ms = millis();

    if (art_rx.received_chunks >= art_rx.total_chunks) {
        uint8_t done_seat = art_rx.seat;
        Serial.printf("[NET] Received full art 0x%08lx for seat %u (%u bytes)\n",
                      (unsigned long)art_rx.art_hash, (unsigned)done_seat,
                      (unsigned)art_rx.total_bytes);
        knobby_art_store_and_decode_jpeg((int)done_seat, art_rx.card_name,
                                         art_rx.buf, art_rx.total_bytes);
        if (done_seat < NET_SYNC_MAX_PLAYERS) {
            art_want[done_seat].needed = false;
        }
        art_rx_reset();
    }
}

/* ---------- ESP-NOW RX callback (WiFi task) ---------- */

static void on_data_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    knobby_net_packet_t pkt = {};
    knobby_net_rx_t rx;
    if (!net_active || rx_queue == NULL) return;
    if (len < (int)KNOBBY_NET_HDR_LEN || len > (int)sizeof(pkt)) return;
    memcpy(&pkt, data, (size_t)len);
    if (pkt.magic != KNOBBY_NET_MAGIC || pkt.version != KNOBBY_NET_VERSION) return;

    if (pkt.type == KNOBBY_PKT_STATE) {
        if (len != (int)KNOBBY_NET_STATE_LEN) return;
        if (pkt.session == 0) return;
        if (sync_status != NET_SYNC_JOINING && (session_id == 0 || pkt.session != session_id)) return;
    } else if (pkt.type == KNOBBY_PKT_NAMES) {
        if (len != (int)KNOBBY_NET_NAMES_LEN) return;
        if (session_id == 0 || pkt.session != session_id) return;
    } else if (pkt.type == KNOBBY_PKT_COMMANDERS) {
        if (len != (int)KNOBBY_NET_COMMANDERS_LEN) return;
        if (session_id == 0 || pkt.session != session_id) return;
    } else if (pkt.type == KNOBBY_PKT_ART_REQ) {
        if (len != (int)KNOBBY_NET_ART_REQ_LEN) return;
        if (session_id == 0 || pkt.session != session_id) return;
    } else if (pkt.type == KNOBBY_PKT_ART_CHUNK) {
        if (len != (int)KNOBBY_NET_ART_CHUNK_LEN) return;
        if (session_id == 0 || pkt.session != session_id) return;
    } else if (pkt.type == KNOBBY_PKT_INVITE) {
        if (len != (int)KNOBBY_NET_HDR_LEN) return;
        if (sync_status != NET_SYNC_JOINING || pkt.session == 0) return;
    } else {
        return;
    }

    rx.type = pkt.type;
    rx.session = pkt.session;
    rx.body = pkt.body;
    rx.wins_ties = (memcmp(info->src_addr, my_mac, sizeof(my_mac)) > 0) ? 1 : 0;
    xQueueSend(rx_queue, &rx, 0);
}

static bool knobby_net_radio_up(void)
{
    if (net_active) return true;
    if (rx_queue == NULL) {
        rx_queue = xQueueCreate(40, sizeof(knobby_net_rx_t));
        if (rx_queue == NULL) return false;
    }
    xQueueReset(rx_queue);
    WiFi.mode(WIFI_STA);
    if (WiFi.status() != WL_CONNECTED) {
        WiFi.disconnect(false);
    }
    WiFi.setSleep(false);
    WiFi.setTxPower(WIFI_POWER_11dBm); /* Table-range TX power: cuts TX spikes ~50% */
    WiFi.macAddress(my_mac);
    if (esp_now_init() != ESP_OK) {
        WiFi.mode(WIFI_OFF);
        return false;
    }
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, broadcast_mac, sizeof(broadcast_mac));
    peer.channel = 0;
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK ||
        esp_now_register_recv_cb(on_data_recv) != ESP_OK) {
        esp_now_deinit();
        WiFi.mode(WIFI_OFF);
        return false;
    }
    net_active = true;
    return true;
}

static void knobby_net_radio_down(void)
{
    art_clear_all_queues();
    if (!net_active) return;
    net_active = false;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    /* Preserve active Wi-Fi STA connection; only allow modem sleep when idle */
    if (WiFi.status() == WL_CONNECTED) {
        WiFi.setSleep(true);
    } else if (!knobby_scryfall_busy() && !knobby_ota_is_active()) {
        knobby_wifi_set_enabled_esp(false, NULL, NULL);
    }
}

static void knobby_net_send(uint8_t type)
{
    knobby_net_packet_t pkt = {};
    if (!net_active || session_id == 0) return;
    pkt.magic   = KNOBBY_NET_MAGIC;
    pkt.version = KNOBBY_NET_VERSION;
    pkt.type    = type;
    pkt.session = session_id;

    if (type == KNOBBY_PKT_STATE) {
        net_sync_fill_state(&pkt.body.state);
        if (esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_STATE_LEN) == ESP_OK) {
            last_tx_ms = millis();
        }
        knobby_web_bridge_notify_change();
    } else if (type == KNOBBY_PKT_NAMES) {
        net_sync_fill_names(&pkt.body.names);
        esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_NAMES_LEN);
        knobby_web_bridge_notify_change();
    } else if (type == KNOBBY_PKT_COMMANDERS) {
        net_sync_fill_commanders(&pkt.body.commanders);
        esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_COMMANDERS_LEN);
        knobby_web_bridge_notify_change();
    } else if (type == KNOBBY_PKT_INVITE) {
        if (esp_now_send(broadcast_mac, (const uint8_t *)&pkt, KNOBBY_NET_HDR_LEN) == ESP_OK) {
            last_ping_ms = millis();
        }
    }
}

bool knobby_net_active(void)
{
    return net_active;
}

void knobby_net_process(void)
{
    knobby_net_rx_t rx;
    uint32_t now;

    if (!net_active || rx_queue == NULL) return;

    while (xQueueReceive(rx_queue, &rx, 0) == pdTRUE) {
        if (rx.type == KNOBBY_PKT_STATE) {
            if (sync_status == NET_SYNC_JOINING && rx.session != 0) {
                net_sync_reset_versions();
                session_id = rx.session;
                sync_status = NET_SYNC_IN_GAME;
                is_host_flag = false;
                /* Send epoch-0 ping first so Host replies with names & commanders */
                knobby_net_send(KNOBBY_PKT_STATE);
                net_sync_apply_state(&rx.body.state, rx.wins_ties);
                knobby_web_bridge_notify_change();
            } else if (rx.session == session_id && session_id != 0) {
                net_sync_apply_state(&rx.body.state, rx.wins_ties);
                knobby_web_bridge_notify_change();
            }
        } else if (rx.type == KNOBBY_PKT_NAMES) {
            if (rx.session == session_id && session_id != 0) {
                net_sync_apply_names(&rx.body.names, rx.wins_ties);
                knobby_web_bridge_notify_change();
            }
        } else if (rx.type == KNOBBY_PKT_COMMANDERS) {
            if (rx.session == session_id && session_id != 0) {
                net_sync_apply_commanders(&rx.body.commanders, rx.wins_ties);
                knobby_web_bridge_notify_change();
            }
        } else if (rx.type == KNOBBY_PKT_ART_REQ) {
            if (rx.session == session_id && session_id != 0) {
                art_tx_begin(rx.body.art_req.seat, rx.body.art_req.art_hash);
            }
        } else if (rx.type == KNOBBY_PKT_ART_CHUNK) {
            if (rx.session == session_id && session_id != 0) {
                art_rx_handle_chunk(&rx.body.art_chunk);
            }
        } else if (rx.type == KNOBBY_PKT_INVITE && sync_status == NET_SYNC_JOINING) {
            net_sync_reset_versions();
            session_id = rx.session;
            sync_status = NET_SYNC_IN_GAME;
            is_host_flag = false;
            /* Immediately nudge Host with epoch-0 state so full 6P roster syncs right away */
            knobby_net_send(KNOBBY_PKT_STATE);
        }
    }

    now = millis();
    art_tx_step(now);

    art_rx_step(now);

    if (sync_status == NET_SYNC_HOSTING) {
        /* Never expire the invite window while Host is still in Table Setup lobby;
           once the match starts, keep pairing open for the grace window. */
        if (!net_sync_host_match_started()) {
            pair_window_end_ms = now + KNOBBY_NET_PAIR_WINDOW_MS;
        }
        if (net_sync_host_match_started() && (int32_t)(now - pair_window_end_ms) >= 0) {
            sync_status = NET_SYNC_IN_GAME;
            knobby_net_send(KNOBBY_PKT_NAMES);
            knobby_net_send(KNOBBY_PKT_COMMANDERS);
        } else {
            if (now - last_ping_ms >= KNOBBY_NET_PING_PERIOD_MS) {
                knobby_net_send(KNOBBY_PKT_INVITE);
            }
            if (now - last_invite_ms >= KNOBBY_NET_INVITE_PERIOD_MS) {
                last_invite_ms = now;
                knobby_net_send(KNOBBY_PKT_NAMES);
                knobby_net_send(KNOBBY_PKT_COMMANDERS);
                knobby_net_send(KNOBBY_PKT_STATE);
            }
        }
    } else if (sync_status == NET_SYNC_JOINING) {
        if ((int32_t)(now - pair_window_end_ms) >= 0) {
            net_sync_leave_game();
            return;
        }
        /* Offline joiner hops 2.4 GHz channels so it finds a Host whether
         * the Host is on channel 1 (offline/hotspot) or a router channel. */
        if (WiFi.status() != WL_CONNECTED && (now - join_last_hop_ms) >= KNOBBY_NET_JOIN_HOP_MS) {
            join_last_hop_ms = now;
            join_hop_idx = (uint8_t)((join_hop_idx + 1u) % 13u);
            esp_wifi_set_channel(join_channels[join_hop_idx], WIFI_SECOND_CHAN_NONE);
        }
    } else if (sync_status == NET_SYNC_IN_GAME) {
        if (now - last_tx_ms >= KNOBBY_NET_BEACON_MS) {
            knobby_net_send(KNOBBY_PKT_STATE);
        }
        /* Keep sending low-rate invites from Host if a 5th/6th knob joins late */
        if (is_host_flag && (now - last_ping_ms >= KNOBBY_NET_SLOW_INVITE_MS)) {
            knobby_net_send(KNOBBY_PKT_INVITE);
        }
    }
}

/* ---------- C API called from src/ ---------- */

extern "C" void net_sync_send_state(void)
{
    knobby_net_send(KNOBBY_PKT_STATE);
}

extern "C" void net_sync_send_names(void)
{
    knobby_net_send(KNOBBY_PKT_NAMES);
}

extern "C" void net_sync_send_commanders(void)
{
    knobby_net_send(KNOBBY_PKT_COMMANDERS);
}

extern "C" void net_sync_send_reply(void)
{
    uint32_t now = millis();
    if (now - last_reply_ms < KNOBBY_NET_REPLY_MIN_MS) return;
    last_reply_ms = now;
    knobby_net_send(KNOBBY_PKT_STATE);
    knobby_net_send(KNOBBY_PKT_NAMES);
    knobby_net_send(KNOBBY_PKT_COMMANDERS);
}

extern "C" void net_sync_request_art(int seat, const char *card_name)
{
    if (!net_active || session_id == 0) return;
    if (seat < 0 || seat >= NET_SYNC_MAX_PLAYERS) return;
    if (!card_name || !card_name[0]) return;

    uint32_t h = knobby_art_hash(card_name);
    if (h == 0) return;

    /* Queue per seat so syncing 4 commanders at once never clobbers earlier seats */
    art_want[seat].needed = true;
    art_want[seat].art_hash = h;
    art_want[seat].retries = 0;
    snprintf(art_want[seat].card_name, sizeof(art_want[seat].card_name), "%s", card_name);
    art_rx_step(millis());
}

extern "C" int net_sync_start_game(void)
{
    if (!knobby_net_radio_up()) return 0;
    if (session_id == 0) {
        do {
            session_id = esp_random();
        } while (session_id == 0);
        net_sync_begin_game();
    }
    is_host_flag = true;
    if (local_seat_idx < 0) {
        local_seat_idx = 0;
        table_seat_claims |= (uint8_t)(1u << 0);
    }
    sync_status = NET_SYNC_HOSTING;
    pair_window_end_ms = millis() + KNOBBY_NET_PAIR_WINDOW_MS;
    last_invite_ms = 0;
    last_ping_ms = 0;
    knobby_net_send(KNOBBY_PKT_INVITE);
    knobby_net_send(KNOBBY_PKT_NAMES);
    knobby_net_send(KNOBBY_PKT_COMMANDERS);
    knobby_net_send(KNOBBY_PKT_STATE);
    return 1;
}

extern "C" int net_sync_join_game(void)
{
    if (!knobby_net_radio_up()) return 0;
    session_id = 0;
    is_host_flag = false;
    table_seat_claims = 0;
    sync_status = NET_SYNC_JOINING;
    pair_window_end_ms = millis() + KNOBBY_NET_PAIR_WINDOW_MS;
    join_hop_idx = 0;
    join_last_hop_ms = millis();
    if (WiFi.status() != WL_CONNECTED) {
        esp_wifi_set_channel(join_channels[0], WIFI_SECOND_CHAN_NONE);
    }
    return 1;
}

extern "C" void net_sync_leave_game(void)
{
    knobby_web_bridge_stop();
    session_id = 0;
    is_host_flag = false;
    local_seat_idx = -1;
    table_seat_claims = 0;
    sync_status = NET_SYNC_OFF;
    knobby_net_radio_down();
}

extern "C" int net_sync_status(void)
{
    return sync_status;
}

extern "C" int net_sync_code(void)
{
    if (session_id == 0) return -1;
    return (int)(session_id % 10000u);
}

extern "C" uint32_t net_sync_session_id(void)
{
    return session_id;
}

extern "C" bool net_sync_is_host(void)
{
    return is_host_flag && (sync_status == NET_SYNC_HOSTING || sync_status == NET_SYNC_IN_GAME);
}

extern "C" int net_sync_get_local_seat(void)
{
    return local_seat_idx;
}

extern "C" void net_sync_set_local_seat(int seat)
{
    if (seat < -1 || seat >= NET_SYNC_MAX_PLAYERS) return;
    if (local_seat_idx >= 0 && local_seat_idx < NET_SYNC_MAX_PLAYERS) {
        table_seat_claims &= (uint8_t)~(1u << local_seat_idx);
    }
    local_seat_idx = seat;
    if (local_seat_idx >= 0) {
        table_seat_claims |= (uint8_t)(1u << local_seat_idx);
    }
    if (net_active && session_id != 0) {
        net_sync_send_state();
    }
}

extern "C" uint8_t net_sync_get_seat_claims(void)
{
    uint8_t m = table_seat_claims;
    if (local_seat_idx >= 0 && local_seat_idx < NET_SYNC_MAX_PLAYERS) {
        m |= (uint8_t)(1u << local_seat_idx);
    }
    return m;
}

extern "C" void net_sync_merge_seat_claims(uint8_t mask)
{
    table_seat_claims |= mask;
    if (local_seat_idx >= 0 && local_seat_idx < NET_SYNC_MAX_PLAYERS) {
        table_seat_claims |= (uint8_t)(1u << local_seat_idx);
    }
}
