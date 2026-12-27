#include "sim_stubs.h"
#include "board_detect.h"
#include "bidi_switch_knob.h"
#include "knobby_leds.h"
#include "knobby_audio.h"
#include "knobby_haptics.h"
#include "knobby_ota.h"
#include "esp_err.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/ledc.h"
#include "esp_random.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

/* ---- sim_millis ---- */

static uint32_t sim_tick_ms = 0;

uint32_t sim_millis(void)
{
    return sim_tick_ms;
}

void sim_tick_advance(uint32_t ms)
{
    sim_tick_ms += ms;
}

/* ---- Board detection (K518 & K718) ---- */

/* Pin tables come from knobby/board_pins.c (shared with firmware). */

const board_pins_t *board = NULL;
static const board_pins_t *selected_board = &board_k518;
bool sim_verbose_hw = false;

static int eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

int sim_set_board(const char *name)
{
    if (name == NULL) return 0;
    if (eq_ci(name, "k518") || eq_ci(name, "jc3636k518") || eq_ci(name, "waveshare")) {
        selected_board = &board_k518;
        return 1;
    }
    if (eq_ci(name, "k718") || eq_ci(name, "jc3636k718") || eq_ci(name, "jc3636k718c_i") || eq_ci(name, "guition")) {
        selected_board = &board_k718;
        return 1;
    }
    return 0;
}

bool sim_board_is_k718(void)
{
    return (board != NULL) ? (board == &board_k718) : (selected_board == &board_k718);
}

void sim_print_hw_summary(void)
{
    const board_pins_t *b = board ? board : selected_board;
    printf("[SIM HW] Board=%s (%s) | Haptics=%s | LEDs=%d (GPIO%d) | Audio=%s (vol=%d%%) | Mirror=(%d,%d)\n",
           b->name,
           KNOBBY_FW_VERSION,
           b->haptic_is_erm ? "DRV2605-ERM" : "DRV2605-LRA",
           b->led_count,
           b->led_pin,
           (b->i2s_bck >= 0) ? "PCM5100A-I2S" : "none",
           knobby_audio_get_volume(),
           b->mirror_x ? 1 : 0,
           b->mirror_y ? 1 : 0);
}

void board_detect(void)
{
    board = selected_board ? selected_board : &board_k518;
    knobby_haptics_init();
    knobby_leds_init();
    knobby_audio_init();
    if (sim_verbose_hw) {
        sim_print_hw_summary();
    }
}

/* ---- In-memory NVS store ---- */

#define NVS_MAX_ENTRIES 32
#define NVS_KEY_LEN     16
#define NVS_BLOB_MAX    256

typedef struct {
    char     key[NVS_KEY_LEN];
    int64_t  int_value;
    uint8_t  blob[NVS_BLOB_MAX];
    size_t   blob_len;
    int      has_int;
    int      has_blob;
} nvs_entry_t;

static nvs_entry_t nvs_store[NVS_MAX_ENTRIES];
static int nvs_count = 0;

static nvs_entry_t *nvs_find(const char *key)
{
    int i;
    for (i = 0; i < nvs_count; i++) {
        if (strcmp(nvs_store[i].key, key) == 0)
            return &nvs_store[i];
    }
    return NULL;
}

static nvs_entry_t *nvs_find_or_create(const char *key)
{
    nvs_entry_t *e = nvs_find(key);
    if (e) return e;
    if (nvs_count >= NVS_MAX_ENTRIES) return NULL;
    e = &nvs_store[nvs_count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->key, NVS_KEY_LEN, "%s", key);
    return e;
}

void sim_nvs_preset_i8(const char *key, int8_t value)
{
    nvs_entry_t *e = nvs_find_or_create(key);
    if (e) { e->int_value = value; e->has_int = 1; }
}

void sim_nvs_preset_i16(const char *key, int16_t value)
{
    nvs_entry_t *e = nvs_find_or_create(key);
    if (e) { e->int_value = value; e->has_int = 1; }
}

void sim_nvs_preset_u32(const char *key, uint32_t value)
{
    nvs_entry_t *e = nvs_find_or_create(key);
    if (e) { e->int_value = value; e->has_int = 1; }
}

/* NVS API stubs */

esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_OK; }

esp_err_t nvs_open(const char *namespace_name, int open_mode, nvs_handle_t *out_handle)
{
    (void)namespace_name;
    (void)open_mode;
    if (out_handle) *out_handle = 1;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle) { (void)handle; }

esp_err_t nvs_get_i8(nvs_handle_t handle, const char *key, int8_t *out_value)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find(key);
    if (e && e->has_int) { *out_value = (int8_t)e->int_value; return ESP_OK; }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t nvs_get_i16(nvs_handle_t handle, const char *key, int16_t *out_value)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find(key);
    if (e && e->has_int) { *out_value = (int16_t)e->int_value; return ESP_OK; }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out_value, size_t *length)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find(key);
    if (e && e->has_blob) {
        size_t copy = (e->blob_len < *length) ? e->blob_len : *length;
        memcpy(out_value, e->blob, copy);
        *length = copy;
        return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t nvs_set_i8(nvs_handle_t handle, const char *key, int8_t value)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find_or_create(key);
    if (e) { e->int_value = value; e->has_int = 1; return ESP_OK; }
    return ESP_FAIL;
}

esp_err_t nvs_set_i16(nvs_handle_t handle, const char *key, int16_t value)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find_or_create(key);
    if (e) { e->int_value = value; e->has_int = 1; return ESP_OK; }
    return ESP_FAIL;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t length)
{
    nvs_entry_t *e;
    (void)handle;
    e = nvs_find_or_create(key);
    if (e && length <= NVS_BLOB_MAX) {
        memcpy(e->blob, value, length);
        e->blob_len = length;
        e->has_blob = 1;
        return ESP_OK;
    }
    return ESP_FAIL;
}

esp_err_t nvs_commit(nvs_handle_t handle) { (void)handle; return ESP_OK; }

/* ---- LEDC (brightness PWM) ---- */

esp_err_t ledc_timer_config(const ledc_timer_config_t *c) { (void)c; return ESP_OK; }
esp_err_t ledc_channel_config(const ledc_channel_config_t *c) { (void)c; return ESP_OK; }
esp_err_t ledc_set_duty(ledc_mode_t m, ledc_channel_t ch, uint32_t d) { (void)m; (void)ch; (void)d; return ESP_OK; }
esp_err_t ledc_update_duty(ledc_mode_t m, ledc_channel_t ch) { (void)m; (void)ch; return ESP_OK; }

/* ---- Rotary encoder ---- */

knob_handle_t iot_knob_create(const knob_config_t *config)
{
    (void)config;
    return (knob_handle_t)1; /* non-NULL dummy */
}

esp_err_t iot_knob_register_cb(knob_handle_t h, knob_event_t e, knob_cb_t cb, void *d)
{
    (void)h; (void)e; (void)cb; (void)d;
    return ESP_OK;
}
esp_err_t iot_knob_unregister_cb(knob_handle_t h, knob_event_t e) { (void)h; (void)e; return ESP_OK; }
knob_event_t iot_knob_get_event(knob_handle_t h) { (void)h; return KNOB_NONE; }
int iot_knob_get_count_value(knob_handle_t h) { (void)h; return 0; }
esp_err_t iot_knob_clear_count_value(knob_handle_t h) { (void)h; return ESP_OK; }
esp_err_t iot_knob_resume(void) { return ESP_OK; }
esp_err_t iot_knob_stop(void) { return ESP_OK; }
void iot_knob_prepare_sleep(void) {}
void iot_knob_wake(void) {}
bool iot_knob_is_active(void) { return false; }
esp_err_t knob_gpio_init(uint32_t gpio_num) { (void)gpio_num; return ESP_OK; }
esp_err_t knob_gpio_deinit(uint32_t gpio_num) { (void)gpio_num; return ESP_OK; }
uint8_t knob_gpio_get_key_level(void *gpio_num) { (void)gpio_num; return 0; }

/* ---- Battery & USB ---- */

float sim_battery_voltage = 4.0f;
bool  sim_usb_connected = false;

float knob_read_battery_voltage(void) { return sim_battery_voltage; }
bool  knob_usb_connected(void)        { return sim_usb_connected; }

/* ---- Display ---- */

void scr_display_on(void) { /* no-op in simulator */ }

/* Physical display rotation: firmware sets the panel's MADCTL flags; the
   sim records the value and the flush callbacks remap pixels to match. */
int sim_display_rotation = 0;

void display_apply_rotation(int rot) { sim_display_rotation = rot & 3; }

/* ---- Random (cryptographically seeded on Web, time-seeded xorshift32 on Desktop) ---- */

#ifdef __EMSCRIPTEN__
EM_JS(uint32_t, js_crypto_random_u32, (void), {
    var a = new Uint32Array(1);
    if (typeof crypto !== "undefined" && crypto.getRandomValues) {
        crypto.getRandomValues(a);
        return a[0] >>> 0;
    }
    return (Math.random() * 4294967296) >>> 0;
});

uint32_t esp_random(void)
{
    return js_crypto_random_u32();
}
#else
static uint32_t sim_rng_state = 0;

uint32_t esp_random(void)
{
    if (sim_rng_state == 0) {
        sim_rng_state = (uint32_t)time(NULL) ^ ((uint32_t)clock() << 16) ^ 0xA511E9B3u;
        if (sim_rng_state == 0) sim_rng_state = 0x6D2B79F5u;
    }
    uint32_t x = sim_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    sim_rng_state = x;
    return x;
}
#endif

/* ---- Table Sync ---- */

/* Radio bridges implemented by knobby/knobby_net.cpp on firmware; the
   simulator has no radio. Firmware sessions are RAM-only, so the fake
   session lives in the sim's NVS store purely as a screenshot fixture:
   --table-sync / --table-session preset it, and Start/Join/Leave behave
   sensibly in the interactive sim (Join succeeds immediately — there is
   no table to join). */
#include "net_sync.h"
#include "knobby_web_bridge.h"

static int64_t sim_nvs_value(const char *key)
{
    nvs_entry_t *e = nvs_find(key);
    return (e && e->has_int) ? e->int_value : 0;
}

/* Table Sync v2 simulator + Live Phone Mode bridge state */
static bool    sim_net_host = false;
static int     sim_local_seat = -1;
static uint8_t sim_seat_claims = 0;
static bool    sim_bridge_live = false;
static bool    sim_bridge_applying = false;

#ifdef __EMSCRIPTEN__
EM_JS(void, js_bridge_post_pkt, (int type, const uint8_t *ptr, int len), {
    if (typeof window !== "undefined" && window.__knobbyBridgeSend) {
        window.__knobbyBridgeSend(type, ptr, len);
    }
});
#endif

static void sim_bridge_emit(int type)
{
#ifdef __EMSCRIPTEN__
    if (!sim_bridge_live || sim_bridge_applying) return;
    if (type == 0) {
        net_sync_state_t st;
        net_sync_fill_state(&st);
        js_bridge_post_pkt(0, (const uint8_t *)&st, (int)sizeof(st));
    } else if (type == 2) {
        net_sync_names_t nm;
        net_sync_fill_names(&nm);
        js_bridge_post_pkt(2, (const uint8_t *)&nm, (int)sizeof(nm));
    } else if (type == 3) {
        net_sync_commanders_t cm;
        net_sync_fill_commanders(&cm);
        js_bridge_post_pkt(3, (const uint8_t *)&cm, (int)sizeof(cm));
    }
#else
    (void)type;
#endif
}

void net_sync_set_local_seat(int seat)
{
    if (sim_local_seat >= 0 && sim_local_seat < 6) {
        sim_seat_claims &= (uint8_t)~(1u << sim_local_seat);
    }
    sim_local_seat = seat;
    if (seat >= 0 && seat < 6) {
        sim_seat_claims |= (uint8_t)(1u << seat);
    }
    if (sim_bridge_live && !sim_bridge_applying) {
        sim_bridge_emit(0);
    }
}

void net_sync_send_state(void)      { sim_bridge_emit(0); }
void net_sync_send_names(void)      { sim_bridge_emit(2); }
void net_sync_send_reply(void)      { sim_bridge_emit(0); }
void net_sync_send_commanders(void) { sim_bridge_emit(3); }

int net_sync_start_game(void)
{
    sim_nvs_preset_i8("net_sync", 1);
    sim_nvs_preset_u32("net_sessn", (esp_random() % 9999u) + 1u);
    sim_net_host = true;
    if (sim_local_seat < 0) {
        net_sync_set_local_seat(0);
    }
    return 1;
}

int net_sync_join_game(void)
{
    sim_nvs_preset_i8("net_sync", 1);
    sim_nvs_preset_u32("net_sessn", (esp_random() % 9999u) + 1u);
    sim_net_host = false;
    return 1;
}

void net_sync_leave_game(void)
{
    knobby_web_bridge_stop();
    sim_bridge_live = false;
    sim_nvs_preset_i8("net_sync", 0);
    sim_nvs_preset_u32("net_sessn", 0);
    sim_net_host = false;
    sim_local_seat = -1;
    sim_seat_claims = 0;
}

int net_sync_status(void)
{
    if (sim_nvs_value("net_sync") && sim_nvs_value("net_sessn") != 0)
        return NET_SYNC_IN_GAME;
    return NET_SYNC_OFF;
}

int net_sync_code(void)
{
    uint32_t id = (uint32_t)sim_nvs_value("net_sessn");
    return (id != 0) ? (int)(id % 10000u) : -1;
}

uint32_t net_sync_session_id(void)
{
    return (uint32_t)sim_nvs_value("net_sessn");
}

/* ---- Live Phone Mode binary snapshot ingress (matches knobby_web_bridge.cpp) ---- */

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t seq;
    uint32_t session;
    uint16_t state_len;
    uint16_t names_len;
    uint16_t cmdrs_len;
    uint16_t flags;
    uint32_t reserved;
} sim_bridge_snap_hdr_t;

void sim_bridge_enter_live(uint32_t session_id)
{
    if (session_id == 0) session_id = 1;
    sim_bridge_live = true;
    sim_net_host = false;
    sim_local_seat = -1;
    sim_seat_claims = 0;
    sim_nvs_preset_i8("net_sync", 1);
    sim_nvs_preset_u32("net_sessn", session_id);
    net_sync_reset_versions();
}

int sim_bridge_apply_snapshot(const uint8_t *buf, uint32_t len)
{
    if (buf == NULL || len < sizeof(sim_bridge_snap_hdr_t)) return 0;
    sim_bridge_snap_hdr_t hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != 0x4B574231u) return 0;
    if (hdr.state_len != sizeof(net_sync_state_t) ||
        hdr.names_len != sizeof(net_sync_names_t) ||
        hdr.cmdrs_len != sizeof(net_sync_commanders_t)) {
        return 0;
    }
    uint32_t need = (uint32_t)(sizeof(hdr) + hdr.state_len + hdr.names_len + hdr.cmdrs_len);
    if (len < need) return 0;

    if (hdr.session != 0) {
        sim_nvs_preset_u32("net_sessn", hdr.session);
    }

    net_sync_state_t st;
    net_sync_names_t nm;
    net_sync_commanders_t cm;
    uint32_t off = (uint32_t)sizeof(hdr);
    memcpy(&st, buf + off, sizeof(st)); off += (uint32_t)sizeof(st);
    memcpy(&nm, buf + off, sizeof(nm)); off += (uint32_t)sizeof(nm);
    memcpy(&cm, buf + off, sizeof(cm));

    sim_bridge_applying = true;
    net_sync_apply_state(&st, 1);
    net_sync_apply_names(&nm, 1);
    net_sync_apply_commanders(&cm, 1);
    sim_bridge_applying = false;
    return 1;
}

/* ---- Host Phone Join Bridge Simulation Stubs ---- */

static int  sim_wb_mode    = WEB_BRIDGE_OFF;
static int  sim_wb_clients = 0;
static char sim_wb_ssid[36] = "HomeWiFi-5G";
static char sim_wb_url[48]  = "http://192.168.1.42";

void sim_set_web_bridge_demo(int mode, int clients, const char *ssid, const char *url)
{
    sim_wb_mode = mode;
    sim_wb_clients = clients;
    if (ssid && ssid[0]) snprintf(sim_wb_ssid, sizeof(sim_wb_ssid), "%s", ssid);
    if (url && url[0])   snprintf(sim_wb_url, sizeof(sim_wb_url), "%s", url);
}

bool knobby_web_bridge_start(void)
{
    if (sim_wb_mode == WEB_BRIDGE_OFF) {
        sim_wb_mode = WEB_BRIDGE_ROUTER;
        snprintf(sim_wb_ssid, sizeof(sim_wb_ssid), "HomeWiFi");
        snprintf(sim_wb_url, sizeof(sim_wb_url), "http://192.168.1.42");
    }
    return true;
}

void knobby_web_bridge_stop(void)
{
    sim_wb_mode = WEB_BRIDGE_OFF;
    sim_wb_clients = 0;
}

void knobby_web_bridge_process(void) {}
bool knobby_web_bridge_is_active(void) { return sim_wb_mode != WEB_BRIDGE_OFF; }
int  knobby_web_bridge_mode(void) { return sim_wb_mode; }
int  knobby_web_bridge_client_count(void) { return sim_wb_clients; }
void knobby_web_bridge_get_url(char *buf, size_t buf_sz)
{
    if (buf && buf_sz) snprintf(buf, buf_sz, "%s", sim_wb_url);
}
void knobby_web_bridge_get_ssid(char *buf, size_t buf_sz)
{
    if (buf && buf_sz) snprintf(buf, buf_sz, "%s", sim_wb_ssid);
}
void knobby_web_bridge_notify_change(void) {}

/* ---- Shared test fixtures ---- */

/* Populate the event log with random entries (shared by the headless
   and SDL mains so --random-log behaves the same in both). */
#include "damage_log.h"
#include "game.h"

void sim_populate_random_log(void)
{
    int i;
    const uint8_t event_types[] = {LOG_EVT_LIFE, LOG_EVT_CMD_DAMAGE, LOG_EVT_COUNTER};
    /* > LOG_PAGE_SIZE (32) so screenshots exercise the paginated render */
    for (i = 0; i < 40; i++) {
        int player = rand() % 4;
        int delta = (rand() % 20) - 10;
        uint8_t evt = event_types[rand() % 3];
        int source = -1;
        if (delta == 0) delta = 1;
        if (evt == LOG_EVT_CMD_DAMAGE) source = (player + 1) % 4;
        else if (evt == LOG_EVT_COUNTER) { source = rand() % COUNTER_TYPE_COUNT; if (delta < 0) delta = -delta; }
        sim_tick_advance(5000 + (uint32_t)(rand() % 30000));
        damage_log_add(player, delta, evt, source);
    }
}

void net_sync_request_art(int seat, const char *card_name) { (void)seat; (void)card_name; }
bool net_sync_is_host(void) { return sim_net_host; }
int  net_sync_get_local_seat(void) { return sim_local_seat; }
uint8_t net_sync_get_seat_claims(void) { return sim_seat_claims; }
void net_sync_merge_seat_claims(uint8_t mask) { sim_seat_claims |= mask; }

/* ---- K718 WS2812B 13-LED Ring Simulation (safe no-op on K518) ---- */

int     sim_led_count = 0;
uint8_t sim_led_rgb[SIM_LED_MAX_COUNT][3];

void knobby_leds_init(void)
{
    memset(sim_led_rgb, 0, sizeof(sim_led_rgb));
    if (board != NULL && board->led_pin >= 0 && board->led_count > 0) {
        sim_led_count = (board->led_count > SIM_LED_MAX_COUNT) ? SIM_LED_MAX_COUNT : board->led_count;
    } else {
        sim_led_count = 0;
    }
}

void knobby_leds_off(void)
{
    if (sim_led_count <= 0) return;
    memset(sim_led_rgb, 0, sizeof(sim_led_rgb));
}

void knobby_leds_update_match(int active_player,
                              int local_seat,
                              int player_count,
                              bool roulette_active,
                              bool roulette_linger,
                              bool low_clock,
                              bool in_match)
{
    if (sim_led_count <= 0) return;
    memset(sim_led_rgb, 0, sizeof(sim_led_rgb));

    if (!in_match || active_player < 0 || player_count <= 1) {
        return;
    }

    uint8_t cr = 0x24, cg = 0xF0, cb = 0xBE;
    if (roulette_linger) {
        cr = 0xFF; cg = 0xFF; cb = 0xFF;
    } else if (!roulette_active && low_clock) {
        cr = 0xFF; cg = 0x3B; cb = 0x30;
    }

    if (local_seat >= 0) {
        if (active_player == local_seat) {
            for (int i = 0; i < sim_led_count; i++) {
                sim_led_rgb[i][0] = cr;
                sim_led_rgb[i][1] = cg;
                sim_led_rgb[i][2] = cb;
            }
        }
    } else {
        int center = (active_player * sim_led_count) / player_count;
        for (int off = -1; off <= 1; off++) {
            int idx = (center + off + sim_led_count) % sim_led_count;
            sim_led_rgb[idx][0] = cr;
            sim_led_rgb[idx][1] = cg;
            sim_led_rgb[idx][2] = cb;
        }
    }
}

void knobby_leds_set_all_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (sim_led_count <= 0) return;
    for (int i = 0; i < sim_led_count; i++) {
        sim_led_rgb[i][0] = r;
        sim_led_rgb[i][1] = g;
        sim_led_rgb[i][2] = b;
    }
}

/* ---- K718 PCM5100A I2S Speaker Audio Simulation (safe no-op on K518) ---- */

static bool sim_audio_ready = false;
static int  sim_audio_volume = 20;
int sim_audio_play_count = 0;
int sim_audio_last_sfx = -1;

const char *sim_audio_sfx_name(int sfx)
{
    switch (sfx) {
    case SFX_TURN_PASS:    return "SFX_TURN_PASS";
    case SFX_DAMAGE:       return "SFX_DAMAGE";
    case SFX_MENU_NAV:     return "SFX_MENU_NAV";
    case SFX_LIFE_GAIN:    return "SFX_LIFE_GAIN";
    case SFX_PLAYER_DEATH: return "SFX_PLAYER_DEATH";
    case SFX_CLOCK_TICK:   return "SFX_CLOCK_TICK";
    default:               return "SFX_UNKNOWN";
    }
}

void knobby_audio_init(void)
{
    sim_audio_ready = (board != NULL && board->i2s_bck >= 0 && board->i2s_ws >= 0 && board->i2s_dout >= 0);
}

void knobby_audio_play(int sfx)
{
    if (!sim_audio_ready || sim_audio_volume <= 0) return;
    sim_audio_play_count++;
    sim_audio_last_sfx = sfx;
    if (sim_verbose_hw) {
        printf("[SIM AUDIO][%s] play %s (vol=%d%%)\n",
               board ? board->name : "?", sim_audio_sfx_name(sfx), sim_audio_volume);
    }
}

bool knobby_audio_is_active(void) { return false; }

void knobby_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    sim_audio_volume = percent;
    if (sim_verbose_hw) {
        printf("[SIM AUDIO][%s] set_volume=%d%%%s\n",
               board ? board->name : "?",
               sim_audio_volume,
               sim_audio_ready ? "" : " (no speaker on this board)");
    }
}

int knobby_audio_get_volume(void)
{
    return sim_audio_volume;
}

/* ---- Dual-Board DRV2605 Haptics Simulation (K518=LRA, K718=ERM) ---- */

int sim_haptic_count = 0;
int sim_haptic_last_pattern = -1;

const char *sim_haptic_pattern_name(int pattern)
{
    switch (pattern) {
    case HAPTIC_TICK:            return "TICK";
    case HAPTIC_TICK_FIRM:       return "TICK_FIRM";
    case HAPTIC_TURN_PASS:       return "TURN_PASS";
    case HAPTIC_LOW_CLOCK:       return "LOW_CLOCK";
    case HAPTIC_HOURGLASS_BREAK: return "HOURGLASS_BREAK";
    case HAPTIC_LETHAL_CMDR:     return "LETHAL_CMDR";
    case HAPTIC_ELIMINATED:      return "ELIMINATED";
    case HAPTIC_VICTORY:         return "VICTORY";
    default:                     return "UNKNOWN";
    }
}

void knobby_haptics_init(void) {}
void knobby_haptics_sleep(void) {}

void knobby_haptics_play(haptic_pattern_t pattern)
{
    sim_haptic_count++;
    sim_haptic_last_pattern = (int)pattern;
    if (sim_verbose_hw) {
        printf("[SIM HAPTIC][%s/%s] %s\n",
               board ? board->name : "?",
               (board && board->haptic_is_erm) ? "ERM" : "LRA",
               sim_haptic_pattern_name((int)pattern));
    }
}

/* ---- OTA Simulation ---- */

static bool sim_ota_active = false;
static bool sim_ota_avail = false;
static char sim_ota_label[24] = "";
static char sim_ota_notes[64] = "";

void sim_set_ota_update(const char *label, const char *notes)
{
    if (label && label[0] != '\0') {
        sim_ota_avail = true;
        snprintf(sim_ota_label, sizeof(sim_ota_label), "%s", label);
        snprintf(sim_ota_notes, sizeof(sim_ota_notes), "%s",
                 (notes && notes[0]) ? notes : "Simulated OTA update");
    } else {
        sim_ota_avail = false;
        sim_ota_label[0] = '\0';
        sim_ota_notes[0] = '\0';
    }
}

bool knobby_ota_start(void) { sim_ota_active = true; return true; }
void knobby_ota_stop(void)  { sim_ota_active = false; }
void knobby_ota_process(void) {}
bool knobby_ota_is_active(void) { return sim_ota_active; }
bool knobby_ota_has_manifest_url(void) { return true; }
void knobby_ota_check_now(void) {}
void knobby_ota_maybe_auto_check(void) {}
bool knobby_ota_is_checking(void) { return false; }
bool knobby_ota_update_available(void) { return sim_ota_avail; }
bool knobby_ota_start_pull_install(void) { return false; }
bool knobby_ota_is_pull_installing(void) { return false; }
void knobby_ota_get_remote_label(char *buf, size_t buf_sz)
{
    if (buf && buf_sz) snprintf(buf, buf_sz, "%s", sim_ota_label);
}
void knobby_ota_get_remote_notes(char *buf, size_t buf_sz)
{
    if (buf && buf_sz) snprintf(buf, buf_sz, "%s", sim_ota_notes);
}
int knobby_ota_get_progress(void) { return 0; }
void knobby_ota_get_ip(char *buf, size_t buf_sz)
{
    if (buf && buf_sz) snprintf(buf, buf_sz, "127.0.0.1");
}
void knobby_ota_get_status(char *buf, size_t buf_sz)
{
    if (!buf || !buf_sz) return;
    if (sim_ota_avail) {
        snprintf(buf, buf_sz, "Update %s available!", sim_ota_label);
    } else {
        snprintf(buf, buf_sz, "Up to date (" KNOBBY_FW_VERSION ")");
    }
}
const char *knobby_ota_get_board_name(void)
{
    return (board != NULL && board->name != NULL) ? board->name : "ESP32-S3";
}

/* ---- Generic in-memory SPIFFS file stubs for game mods ---- */

#define SIM_SPIFFS_MAX_FILES 8

typedef struct {
    char     path[48];
    uint8_t *data;
    size_t   len;
} sim_spiffs_file_t;

static sim_spiffs_file_t sim_spiffs_files[SIM_SPIFFS_MAX_FILES];
static int sim_spiffs_count = 0;

bool knobby_spiffs_save_file(const char *path, const void *data, size_t len)
{
    if (!path || !data || len == 0) return false;
    for (int i = 0; i < sim_spiffs_count; i++) {
        if (strcmp(sim_spiffs_files[i].path, path) == 0) {
            uint8_t *buf = (uint8_t *)realloc(sim_spiffs_files[i].data, len);
            if (!buf) return false;
            memcpy(buf, data, len);
            sim_spiffs_files[i].data = buf;
            sim_spiffs_files[i].len  = len;
            return true;
        }
    }
    if (sim_spiffs_count >= SIM_SPIFFS_MAX_FILES) return false;
    uint8_t *buf = (uint8_t *)malloc(len);
    if (!buf) return false;
    memcpy(buf, data, len);
    sim_spiffs_file_t *slot = &sim_spiffs_files[sim_spiffs_count++];
    snprintf(slot->path, sizeof(slot->path), "%s", path);
    slot->data = buf;
    slot->len  = len;
    return true;
}

bool knobby_spiffs_load_file(const char *path, void *data, size_t len)
{
    if (!path || !data || len == 0) return false;
    for (int i = 0; i < sim_spiffs_count; i++) {
        if (strcmp(sim_spiffs_files[i].path, path) == 0) {
            if (sim_spiffs_files[i].len != len) return false;
            memcpy(data, sim_spiffs_files[i].data, len);
            return true;
        }
    }
    return false;
}
