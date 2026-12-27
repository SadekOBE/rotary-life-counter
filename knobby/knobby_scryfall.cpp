/* Native ESP32-S3 Wi-Fi + HTTPS Scryfall Search & JPEG Art-Crop Engine.
   Integrates directly with src/profiles.c so on-device Wi-Fi setup, live
   Scryfall commander search, and art_crop JPEG fetching + SPIFFS caching
   work natively on ESP32-S3 hardware without blocking the LVGL UI task. */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <SPIFFS.h>
#include <TJpg_Decoder.h>
#include <esp_heap_caps.h>

#if __has_include("stb_image.h")
#define KNOBBY_USE_STBI 1
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MALLOC(sz)        heap_caps_malloc((sz), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define STBI_REALLOC(p, newsz) heap_caps_realloc((p), (newsz), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define STBI_FREE(p)           heap_caps_free((p))
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#endif
#include <string.h>
#include <stdlib.h>

#include "knobby_scryfall.h"
#include "sheets_config.h"
#include "knobby_net.h"
#include "knobby_ota.h"
#include "knobby_web_bridge.h"

extern "C" {
#include "src/mods/mtg/profiles.h"
}

#define SF_ART_W              180
#define SF_ART_H              132
#define SF_MAX_JPEG_BYTES     (512U * 1024U)
#define SF_MAX_JSON_BYTES     (192U * 1024U)
#define SF_HTTP_TIMEOUT_MS    15000UL
#define SF_WIFI_WAIT_MS       12000UL
#define SF_USER_AGENT         "RotaryLifeCounter/1.0"

static bool spiffs_ready = false;
static volatile bool sf_worker_busy = false;

/* Result queues drained on the main LVGL task via knobby_scryfall_process(). */
typedef struct {
    bool pending;
    bool error;
    int seat;
    char name[COMMANDER_NAME_LEN];
    char url[SCRYFALL_URL_LEN];
    int color_idx;
    uint16_t *rgb565; /* PSRAM buffer of SF_ART_W * SF_ART_H pixels */
} sf_art_done_t;

typedef struct {
    char name[COMMANDER_NAME_LEN];
    char identity[8];
    char url[SCRYFALL_URL_LEN];
    int color_idx;
} sf_search_item_t;

typedef struct {
    bool pending;
    bool error;
    int seat;
    int count;
    sf_search_item_t items[MAX_SCRYFALL_RESULTS];
} sf_search_done_t;

static sf_art_done_t art_done = {};
static sf_search_done_t search_done = {};

typedef struct {
    bool pending;
    bool ok;
    char *body;
} sf_sheets_done_t;

typedef struct {
    bool pending;
    bool connected;
    char ssid[33];
    char pass[65];
} sf_boot_wifi_done_t;

static sf_sheets_done_t sheets_done = {};
static sf_boot_wifi_done_t boot_wifi_done = {};
static volatile bool sheets_worker_busy = false;
static volatile bool boot_wifi_busy = false;
static volatile bool boot_wifi_cancel = false;
static volatile int  boot_wifi_stage = 0; /* 0=idle, 1=scanning, 2=connecting */
static volatile bool wifi_off_pending = false;
static portMUX_TYPE sf_mux = portMUX_INITIALIZER_UNLOCKED;
static char sheets_err_msg[48] = {0};

static void set_sheets_err(const char *msg)
{
    portENTER_CRITICAL(&sf_mux);
    snprintf(sheets_err_msg, sizeof(sheets_err_msg), "%s", msg ? msg : "");
    portEXIT_CRITICAL(&sf_mux);
}

/* TJpg_Decoder scratch state (single worker at a time). */
static uint16_t *dec_tmp_buf = NULL;
static uint16_t dec_src_w = 0;
static uint16_t dec_src_h = 0;

static uint32_t fnv1a_lower(const char *s)
{
    uint32_t h = 2166136261u;
    while (s && *s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        h ^= (uint8_t)c;
        h *= 16777619u;
    }
    return h;
}

static String url_encode(const char *str)
{
    String out;
    static const char hex[] = "0123456789ABCDEF";
    while (str && *str) {
        unsigned char c = (unsigned char)*str++;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else if (c == ' ') {
            out += "%20";
        } else {
            out += '%';
            out += hex[(c >> 4) & 0x0F];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

static int color_idx_from_identity(const char *id)
{
    if (!id || !id[0]) return 15; /* Colorless */
    bool w = strchr(id, 'W') != NULL;
    bool u = strchr(id, 'U') != NULL;
    bool b = strchr(id, 'B') != NULL;
    bool r = strchr(id, 'R') != NULL;
    bool g = strchr(id, 'G') != NULL;
    int n = (int)w + (int)u + (int)b + (int)r + (int)g;
    if (n >= 4) return 1;
    if (n == 3) {
        if (w && b && r) return 10;
        if (u && b && g) return 12;
        if (b && r && g) return 5;
        if (u && r && g) return 6;
        return 13;
    }
    if (n == 2) {
        if (u && b) return 9;
        if (u && r) return 2;
        if (b && g) return 8;
        if (w && b) return 11;
        if (w && r) return 5;
        return 0;
    }
    if (w) return 11;
    if (u) return 2;
    if (b) return 9;
    if (r) return 4;
    if (g) return 8;
    return 15;
}

static bool tjpgd_cb(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap)
{
    if (dec_tmp_buf == NULL) return false;
    if (y >= (int16_t)dec_src_h || x >= (int16_t)dec_src_w) return true;

    uint16_t copy_w = w;
    if (x + copy_w > dec_src_w) copy_w = dec_src_w - x;

    for (uint16_t row = 0; row < h; row++) {
        int16_t dy = y + row;
        if (dy < 0 || dy >= (int16_t)dec_src_h) continue;
        memcpy(&dec_tmp_buf[(size_t)dy * dec_src_w + x],
               &bitmap[(size_t)row * w],
               (size_t)copy_w * sizeof(uint16_t));
    }
    return true;
}

/* Scales decoded RGB565 (big-endian if swapped) to SF_ART_W x SF_ART_H,
   applying the 64% readability scrim and LV_COLOR_16_SWAP byte order. */
static uint16_t *decode_jpeg_to_artcrop(const uint8_t *jpg_data, size_t jpg_len)
{
    uint16_t w = 0, h = 0;
    uint8_t scale = 1;

    if (!jpg_data || jpg_len < 16) {
        Serial.printf("[SF] Decode skipped: len=%u\n", (unsigned)jpg_len);
        return NULL;
    }

#ifdef KNOBBY_USE_STBI
    {
        int sw = 0, sh = 0, comp = 0;
        uint8_t *rgb = stbi_load_from_memory(jpg_data, (int)jpg_len, &sw, &sh, &comp, 3);
        if (!rgb || sw <= 0 || sh <= 0) {
            Serial.printf("[SF] stbi_load failed: %s (len=%u)\n",
                          stbi_failure_reason() ? stbi_failure_reason() : "unknown",
                          (unsigned)jpg_len);
            if (rgb) stbi_image_free(rgb);
            return NULL;
        }
        uint16_t *out = (uint16_t *)heap_caps_malloc(
            (size_t)SF_ART_W * SF_ART_H * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!out) {
            stbi_image_free(rgb);
            return NULL;
        }

        uint32_t dec_w = (uint32_t)sw;
        uint32_t dec_h = (uint32_t)sh;
        uint32_t off_x = 0, off_y = 0, crop_w = dec_w, crop_h = dec_h;
        if (dec_h > dec_w) {
            /* Portrait full-card fallback (version=normal): crop the MTG art box */
            off_x = (dec_w * 8U) / 100U;
            off_y = (dec_h * 12U) / 100U;
            crop_w = (dec_w * 84U) / 100U;
            crop_h = (dec_h * 44U) / 100U;
        } else {
            if (dec_w * SF_ART_H > dec_h * SF_ART_W) {
                crop_w = (dec_h * SF_ART_W) / SF_ART_H;
            } else {
                crop_h = (dec_w * SF_ART_H) / SF_ART_W;
            }
            off_x = (dec_w - crop_w) / 2U;
            off_y = (dec_h - crop_h) / 2U;
        }

        for (uint32_t dy = 0; dy < SF_ART_H; dy++) {
            uint32_t sy = off_y + (dy * crop_h) / SF_ART_H;
            const uint8_t *srow = &rgb[(sy * dec_w + off_x) * 3U];
            uint16_t *drow = &out[dy * SF_ART_W];
            for (uint32_t dx = 0; dx < SF_ART_W; dx++) {
                uint32_t sx = (dx * crop_w) / SF_ART_W;
                const uint8_t *px = &srow[sx * 3U];
                uint8_t r8 = (uint8_t)(((uint16_t)px[0] * 164U) >> 8);
                uint8_t g8 = (uint8_t)(((uint16_t)px[1] * 164U) >> 8);
                uint8_t b8 = (uint8_t)(((uint16_t)px[2] * 164U) >> 8);
                uint16_t dimmed = (uint16_t)(((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
#if LV_COLOR_16_SWAP
                drow[dx] = (uint16_t)((dimmed << 8) | (dimmed >> 8));
#else
                drow[dx] = dimmed;
#endif
            }
        }

        stbi_image_free(rgb);
        Serial.printf("[SF] stbi decoded %dx%d -> %ux%u\n",
                      sw, sh, (unsigned)SF_ART_W, (unsigned)SF_ART_H);
        return out;
    }
#endif
    if (jpg_data[0] != 0xFF || jpg_data[1] != 0xD8) {
        Serial.printf("[SF] Not a JPEG (magic=%02X %02X %02X %02X, len=%u)\n",
                      jpg_data[0], jpg_data[1], jpg_data[2], jpg_data[3], (unsigned)jpg_len);
        return NULL;
    }
    JRESULT sz_rc = TJpgDec.getJpgSize(&w, &h, jpg_data, jpg_len);
    if (sz_rc != JDR_OK || w == 0 || h == 0) {
        Serial.printf("[SF] TJpgDec.getJpgSize failed rc=%d (%ux%u, len=%u)\n",
                      (int)sz_rc, (unsigned)w, (unsigned)h, (unsigned)jpg_len);
        return NULL;
    }

    if (w >= 720 && h >= 520) scale = 2;
    if (w >= 1440 && h >= 1040) scale = 4;

    uint16_t dec_w = (w + scale - 1) / scale;
    uint16_t dec_h = (h + scale - 1) / scale;
    size_t tmp_bytes = (size_t)dec_w * (size_t)dec_h * sizeof(uint16_t);

    dec_tmp_buf = (uint16_t *)heap_caps_malloc(tmp_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (dec_tmp_buf == NULL) return NULL;
    dec_src_w = dec_w;
    dec_src_h = dec_h;

    TJpgDec.setJpgScale(scale);
    TJpgDec.setSwapBytes(false); /* Keep native RGB565 for scrim math */
    TJpgDec.setCallback(tjpgd_cb);

    JRESULT dr_rc = TJpgDec.drawJpg(0, 0, jpg_data, jpg_len);
    if (dr_rc != JDR_OK) {
        Serial.printf("[SF] TJpgDec.drawJpg failed rc=%d (%ux%u, scale=%u)\n",
                      (int)dr_rc, (unsigned)w, (unsigned)h, (unsigned)scale);
        heap_caps_free(dec_tmp_buf);
        dec_tmp_buf = NULL;
        return NULL;
    }
    Serial.printf("[SF] Decoded JPEG %ux%u (scale=%u) -> %ux%u\n",
                  (unsigned)w, (unsigned)h, (unsigned)scale, (unsigned)SF_ART_W, (unsigned)SF_ART_H);

    uint16_t *out = (uint16_t *)heap_caps_malloc(
        (size_t)SF_ART_W * SF_ART_H * sizeof(uint16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (out == NULL) {
        heap_caps_free(dec_tmp_buf);
        dec_tmp_buf = NULL;
        return NULL;
    }

    /* Center-crop to match 180:132 aspect ratio, then nearest-neighbor scale. */
    uint32_t crop_w = dec_w;
    uint32_t crop_h = dec_h;
    if ((uint32_t)dec_w * SF_ART_H > (uint32_t)dec_h * SF_ART_W) {
        crop_w = ((uint32_t)dec_h * SF_ART_W) / SF_ART_H;
    } else {
        crop_h = ((uint32_t)dec_w * SF_ART_H) / SF_ART_W;
    }
    uint32_t off_x = (dec_w - crop_w) / 2;
    uint32_t off_y = (dec_h - crop_h) / 2;

    for (uint32_t dy = 0; dy < SF_ART_H; dy++) {
        uint32_t sy = off_y + (dy * crop_h) / SF_ART_H;
        const uint16_t *srow = &dec_tmp_buf[sy * dec_w + off_x];
        uint16_t *drow = &out[dy * SF_ART_W];
        for (uint32_t dx = 0; dx < SF_ART_W; dx++) {
            uint32_t sx = (dx * crop_w) / SF_ART_W;
            uint16_t p = srow[sx];
            /* Unpack RGB565, dim to ~64% luminance for white-text readability */
            uint8_t r = (uint8_t)((((p >> 11) & 0x1F) * 164) >> 8);
            uint8_t g = (uint8_t)((((p >> 5)  & 0x3F) * 164) >> 8);
            uint8_t b = (uint8_t)(((p         & 0x1F) * 164) >> 8);
            uint16_t dimmed = (uint16_t)((r << 11) | (g << 5) | b);
#if LV_COLOR_16_SWAP
            drow[dx] = (uint16_t)((dimmed << 8) | (dimmed >> 8));
#else
            drow[dx] = dimmed;
#endif
        }
    }

    heap_caps_free(dec_tmp_buf);
    dec_tmp_buf = NULL;
    return out;
}

static bool wait_for_wifi_connected(void)
{
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0) < SF_WIFI_WAIT_MS) {
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return WiFi.status() == WL_CONNECTED;
}

/* Bounded, NULL-safe HTTP stream reader directly into PSRAM (zero internal DRAM growth). */
static uint8_t *stream_read_to_psram(HTTPClient &http, size_t max_bytes, size_t *out_len)
{
    *out_len = 0;
    WiFiClient *stream = http.getStreamPtr();
    if (!stream) {
        Serial.println("[HTTP] getStreamPtr() returned NULL");
        return NULL;
    }

    int content_len = http.getSize();
    size_t alloc_sz = (content_len > 0 && (size_t)content_len <= max_bytes)
                        ? (size_t)content_len
                        : max_bytes;

    uint8_t *buf = (uint8_t *)heap_caps_malloc(alloc_sz + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        Serial.printf("[HTTP] PSRAM alloc failed (%u bytes)\n", (unsigned)alloc_sz);
        return NULL;
    }

    size_t got = 0;
    uint32_t last_rx = millis();
    while ((http.connected() || stream->available() > 0) &&
           (content_len < 0 || (int)got < content_len)) {
        int avail = stream->available();
        if (avail > 0) {
            size_t room = alloc_sz - got;
            if (room == 0) break;
            size_t chunk = ((size_t)avail < room) ? (size_t)avail : room;
            if (chunk > 2048U) chunk = 2048U;
            int n = stream->readBytes(buf + got, chunk);
            if (n > 0) {
                got += (size_t)n;
                last_rx = millis();
            } else {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        } else {
            if ((millis() - last_rx) > SF_HTTP_TIMEOUT_MS) break;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    buf[got] = '\0';
    *out_len = got;
    return buf;
}

static uint8_t *https_download_bytes(const String &start_url, size_t max_bytes,
                                     size_t *out_len, int *out_http_code,
                                     const char *accept_hdr)
{
    String cur_url = start_url;
    *out_len = 0;
    *out_http_code = -1;

    WiFi.setSleep(false);
    for (int hop = 0; hop < 5; hop++) {
        int code = -1;
        String loc = "";
        uint8_t *buf = NULL;
        size_t got = 0;

        for (int attempt = 0; attempt < 3; attempt++) {
            if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(500 * attempt));
            WiFiClientSecure *client = new WiFiClientSecure();
            if (!client) return NULL;
            client->setInsecure();
            client->setHandshakeTimeout(20);
            client->setTimeout(SF_HTTP_TIMEOUT_MS / 1000);

            HTTPClient http;
            http.useHTTP10(true); /* Avoid HTTP/1.1 chunked encoding & keep-alive stalls */
            http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
            http.setTimeout(SF_HTTP_TIMEOUT_MS);
            http.setUserAgent(SF_USER_AGENT);
            const char *hdr_keys[] = {"Location"};
            http.collectHeaders(hdr_keys, 1);

            if (!http.begin(*client, cur_url)) {
                Serial.printf("[SF] http.begin failed: %s\n", cur_url.c_str());
                http.end();
                client->stop();
                delete client;
                continue;
            }
            http.addHeader("Accept", (accept_hdr && accept_hdr[0]) ? accept_hdr : "*/*");
            http.addHeader("Accept-Encoding", "identity");

            code = http.GET();
            *out_http_code = code;

            if (code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_FOUND ||
                code == HTTP_CODE_SEE_OTHER || code == HTTP_CODE_TEMPORARY_REDIRECT ||
                code == HTTP_CODE_PERMANENT_REDIRECT) {
                loc = http.header("Location");
                if (loc.length() == 0) loc = http.getLocation();
                Serial.printf("[SF] Redirect %d -> %s\n", code, loc.c_str());
                http.end();
                client->stop();
                delete client;
                break;
            }

            if (code == HTTP_CODE_OK) {
                buf = stream_read_to_psram(http, max_bytes, &got);
                http.end();
                client->stop();
                delete client;
                if (buf && got > 0) {
                    *out_len = got;
                    return buf;
                }
                if (buf) { heap_caps_free(buf); buf = NULL; }
                continue;
            }

            Serial.printf("[SF] HTTP %d for %s (attempt %d/3)\n", code, cur_url.c_str(), attempt + 1);
            http.end();
            client->stop();
            delete client;
            if (code >= 400) return NULL; /* Real HTTP error, don't retry */
        }

        if (code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_FOUND ||
            code == HTTP_CODE_SEE_OTHER || code == HTTP_CODE_TEMPORARY_REDIRECT ||
            code == HTTP_CODE_PERMANENT_REDIRECT) {
            if (loc.length() == 0) return NULL;
            cur_url = loc;
            vTaskDelay(pdMS_TO_TICKS(150));
            continue;
        }
        return NULL;
    }

    Serial.println("[SF] Too many redirects");
    return NULL;
}

/* Minimal JSON string extractor for Scryfall card objects (no extra libs). */
static bool json_extract_string(const char *start, const char *limit,
                                const char *key, char *out, size_t out_len)
{
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(start, pat);
    if (!p || (limit && p >= limit)) return false;
    p += strlen(pat);

    size_t i = 0;
    while (*p && (!limit || p < limit) && i + 1 < out_len) {
        if (*p == '\\' && *(p + 1)) {
            p++;
            if (*p == 'u') {
                /* Skip \uXXXX escape cleanly */
                for (int k = 0; k < 4 && p[1]; k++) p++;
                out[i++] = ' ';
            } else {
                out[i++] = *p;
            }
            p++;
            continue;
        }
        if (*p == '"') break;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static void json_extract_color_identity(const char *start, const char *limit,
                                        char *out, size_t out_len)
{
    const char *p = strstr(start, "\"color_identity\":[");
    size_t i = 0;
    out[0] = '\0';
    if (!p || (limit && p >= limit)) return;
    p += 18;
    while (*p && *p != ']' && (!limit || p < limit) && i + 1 < out_len) {
        if (*p == 'W' || *p == 'U' || *p == 'B' || *p == 'R' || *p == 'G') {
            out[i++] = *p;
        }
        p++;
    }
    out[i] = '\0';
}

static int parse_scryfall_search_json(const char *json, sf_search_item_t *items, int max_items)
{
    const char *cursor = strstr(json, "\"data\":[");
    if (!cursor) return 0;
    cursor += 8;

    int count = 0;
    while (count < max_items) {
        const char *card = strstr(cursor, "\"object\":\"card\"");
        if (!card) break;
        const char *next_card = strstr(card + 15, "\"object\":\"card\"");

        sf_search_item_t *it = &items[count];
        memset(it, 0, sizeof(*it));
        if (json_extract_string(card, next_card, "name", it->name, sizeof(it->name))) {
            json_extract_string(card, next_card, "art_crop", it->url, sizeof(it->url));
            json_extract_color_identity(card, next_card, it->identity, sizeof(it->identity));
            it->color_idx = color_idx_from_identity(it->identity);
            count++;
        }
        if (!next_card) break;
        cursor = next_card;
    }
    return count;
}

/* ---------- Background FreeRTOS Workers ---------- */

typedef struct {
    int seat;
    char card_name[COMMANDER_NAME_LEN];
    char explicit_url[SCRYFALL_URL_LEN];
} art_fetch_job_t;

/* PSRAM-safe internal-RAM bounce-buffered SPIFFS write/read for JPEG art cache. */
static bool spiffs_write_from_psram(const char *path, const uint8_t *src, size_t len)
{
    if (!spiffs_ready || !path || !src || len == 0) return false;
    File f = SPIFFS.open(path, FILE_WRITE);
    if (!f) return false;
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        memcpy(bounce, src + off, n);
        if (f.write(bounce, n) != n) {
            f.close();
            SPIFFS.remove(path);
            return false;
        }
        off += n;
        vTaskDelay(1);
    }
    f.flush();
    f.close();
    return true;
}

static uint8_t *spiffs_read_to_psram(const char *path, size_t *out_len)
{
    if (out_len) *out_len = 0;
    if (!spiffs_ready || !path || !SPIFFS.exists(path)) return NULL;
    File f = SPIFFS.open(path, FILE_READ);
    if (!f) return NULL;
    size_t fsz = f.size();
    if (fsz < 16 || fsz > SF_MAX_JPEG_BYTES) {
        f.close();
        SPIFFS.remove(path);
        return NULL;
    }
    uint8_t *dst = (uint8_t *)heap_caps_malloc(fsz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!dst) {
        f.close();
        return NULL;
    }
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < fsz) {
        size_t n = fsz - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        size_t r = f.read(bounce, n);
        if (r == 0) break;
        memcpy(dst + off, bounce, r);
        off += r;
        if (r < n) break;
    }
    f.close();
    if (off != fsz || dst[0] != 0xFF || dst[1] != 0xD8) {
        heap_caps_free(dst);
        SPIFFS.remove(path);
        return NULL;
    }
    if (out_len) *out_len = fsz;
    return dst;
}

static void art_fetch_task(void *param)
{
    art_fetch_job_t *job = (art_fetch_job_t *)param;
    uint8_t *jpg_buf = NULL;
    size_t jpg_len = 0;
    uint16_t *pixels = NULL;
    char cache_path[32];

    const char *cache_key = (job->card_name[0] != '\0') ? job->card_name : job->explicit_url;
    snprintf(cache_path, sizeof(cache_path), "/sf_%08lx.jpg", (unsigned long)fnv1a_lower(cache_key));

    /* 1. Try instant bounce-buffered SPIFFS cache first (works offline!) */
    jpg_buf = spiffs_read_to_psram(cache_path, &jpg_len);
    if (jpg_buf && jpg_len >= 16) {
        Serial.printf("[SF] Loaded cached art %s (%u bytes)\n", cache_path, (unsigned)jpg_len);
    }

    /* Try decoding cached JPEG first */
    if (jpg_buf && jpg_len >= 16) {
        pixels = decode_jpeg_to_artcrop(jpg_buf, jpg_len);
        heap_caps_free(jpg_buf);
        jpg_buf = NULL;
        jpg_len = 0;
        if (!pixels && spiffs_ready) {
            SPIFFS.remove(cache_path);
        }
    } else if (jpg_buf) {
        heap_caps_free(jpg_buf);
        jpg_buf = NULL;
        jpg_len = 0;
    }

    /* 2. Download over HTTPS with 3-tier fallback if not cached or decode failed */
    if (pixels == NULL) {
        if (wait_for_wifi_connected()) {
            String urls[3];
            int url_count = 0;
            if (job->explicit_url[0] != '\0') {
                urls[url_count++] = String(job->explicit_url);
            }
            if (job->card_name[0] != '\0') {
                String enc = url_encode(job->card_name);
                urls[url_count++] = String("https://api.scryfall.com/cards/named?fuzzy=") +
                                    enc + "&format=image&version=art_crop";
                urls[url_count++] = String("https://api.scryfall.com/cards/named?fuzzy=") +
                                    enc + "&format=image&version=normal";
            }

            for (int u = 0; u < url_count && pixels == NULL; u++) {
                Serial.printf("[SF] GET[%d] seat=%d %s\n", u, job->seat, urls[u].c_str());
                int code = -1;
                size_t got_len = 0;
                uint8_t *dl = https_download_bytes(urls[u], SF_MAX_JPEG_BYTES, &got_len, &code, "*/*");
                Serial.printf("[SF] HTTP %d (%u bytes)\n", code, (unsigned)got_len);
                if (dl && got_len >= 16) {
                    pixels = decode_jpeg_to_artcrop(dl, got_len);
                    if (pixels != NULL && spiffs_ready) {
                        if (spiffs_write_from_psram(cache_path, dl, got_len)) {
                            Serial.printf("[SF] Saved art cache %s (%u bytes)\n", cache_path, (unsigned)got_len);
                        } else {
                            Serial.printf("[SF] Failed saving art cache %s\n", cache_path);
                        }
                    }
                }
                if (dl) heap_caps_free(dl);
            }
        } else {
            Serial.println("[SF] Wi-Fi not connected for art fetch");
        }
    }

    portENTER_CRITICAL(&sf_mux);
    if (art_done.rgb565 != NULL) {
        heap_caps_free(art_done.rgb565);
        art_done.rgb565 = NULL;
    }
    art_done.seat = job->seat;
    snprintf(art_done.name, sizeof(art_done.name), "%s", job->card_name);
    snprintf(art_done.url, sizeof(art_done.url), "%s", job->explicit_url);
    art_done.color_idx = player_commander_color[job->seat];
    art_done.rgb565 = pixels;
    art_done.error = (pixels == NULL);
    art_done.pending = true;
    sf_worker_busy = false;
    portEXIT_CRITICAL(&sf_mux);

    free(job);
    vTaskDelete(NULL);
}

typedef struct {
    int seat;
    int max_results;
    char query[64];
} search_job_t;

static void search_cards_task(void *param)
{
    search_job_t *job = (search_job_t *)param;
    sf_search_item_t local_items[MAX_SCRYFALL_RESULTS];
    int found = 0;

    if (wait_for_wifi_connected()) {
        int code = -1;
        size_t len = 0;
        String url1 = String("https://api.scryfall.com/cards/search?q=") +
                      url_encode(job->query) + "%20is%3Acommander&order=edhrec";
        Serial.printf("[SF] Search %s\n", url1.c_str());
        uint8_t *json = https_download_bytes(url1, SF_MAX_JSON_BYTES, &len, &code, "application/json");
        if (json && len > 0) {
            found = parse_scryfall_search_json((const char *)json, local_items, job->max_results);
        }
        if (json) heap_caps_free(json);

        if (found == 0) {
            String url2 = String("https://api.scryfall.com/cards/search?q=") +
                          url_encode(job->query) + "&order=edhrec";
            json = https_download_bytes(url2, SF_MAX_JSON_BYTES, &len, &code, "application/json");
            if (json && len > 0) {
                found = parse_scryfall_search_json((const char *)json, local_items, job->max_results);
            }
            if (json) heap_caps_free(json);
        }
    }

    Serial.printf("[SF] Search done seat=%d found=%d\n", job->seat, found);
    portENTER_CRITICAL(&sf_mux);
    search_done.seat = job->seat;
    search_done.count = found;
    for (int i = 0; i < found && i < MAX_SCRYFALL_RESULTS; i++) {
        search_done.items[i] = local_items[i];
    }
    search_done.error = (found == 0);
    search_done.pending = true;
    sf_worker_busy = false;
    portEXIT_CRITICAL(&sf_mux);

    free(job);
    vTaskDelete(NULL);
}

static char *https_post_sheets_follow_302(const char *url, const char *json_body, int *out_code)
{
    *out_code = -1;
    if (!url || !url[0]) {
        set_sheets_err("No Sheets URL");
        return NULL;
    }

    size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t max_blk  = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    Serial.printf("[SH] Pre-TLS1 int=%u (maxblk=%u) psram=%u payload=%u\n",
                  (unsigned)free_int, (unsigned)max_blk,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)(json_body ? strlen(json_body) : 0));

    if (max_blk < 36000U) {
        Serial.println("[SH] Aborting POST: insufficient contiguous internal DRAM for TLS");
        set_sheets_err("Low internal RAM");
        return NULL;
    }

    WiFiClientSecure *client = new WiFiClientSecure();
    if (!client) {
        set_sheets_err("TLS alloc failed");
        return NULL;
    }
    client->setInsecure();
    client->setTimeout(20);

    String loc;
    char *direct_buf = NULL;
    int code = -1;

    {
        HTTPClient http;
        http.useHTTP10(true);
        http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
        http.setTimeout(20000);
        http.setUserAgent(SF_USER_AGENT);
        const char *hdr_keys[] = {"Location"};
        http.collectHeaders(hdr_keys, 1);

        if (!http.begin(*client, String(url))) {
            Serial.println("[SH] http.begin failed");
            set_sheets_err("HTTPS begin failed");
            http.end();
            client->stop();
            delete client;
            return NULL;
        }
        http.addHeader("Content-Type", "application/json");
        http.addHeader("Accept", "text/plain");
        http.addHeader("Accept-Encoding", "identity");

        code = http.POST((uint8_t *)json_body, strlen(json_body));
        *out_code = code;
        Serial.printf("[SH] POST HTTP %d\n", code);

        if (code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_FOUND ||
            code == HTTP_CODE_SEE_OTHER || code == HTTP_CODE_TEMPORARY_REDIRECT ||
            code == HTTP_CODE_PERMANENT_REDIRECT) {
            loc = http.header("Location");
            if (loc.length() == 0) loc = http.getLocation();
        } else if (code == HTTP_CODE_OK) {
            /* Stream directly to PSRAM (never http.getString() in internal DRAM!) */
            size_t got = 0;
            direct_buf = (char *)stream_read_to_psram(http, 65536U, &got);
            Serial.printf("[SH] Direct 200 read %u bytes\n", (unsigned)got);
        }

        http.end();
    }

    /* Fully tear down TLS #1 and let LwIP/mbedTLS reclaim sockets & DRAM */
    client->stop();
    delete client;
    client = NULL;

    if (direct_buf != NULL) {
        return direct_buf;
    }

    if (loc.length() > 0) {
        vTaskDelay(pdMS_TO_TICKS(60));
        Serial.printf("[SH] Pre-TLS2 int=%u (maxblk=%u) Redirect -> %.80s...\n",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      loc.c_str());
        size_t out_len = 0;
        int get_code = -1;
        uint8_t *resp = https_download_bytes(loc, 65536U, &out_len, &get_code, "text/plain");
        *out_code = get_code;
        Serial.printf("[SH] Redirect GET HTTP %d (%u bytes)\n", get_code, (unsigned)out_len);
        if (!resp) {
            char emsg[48];
            snprintf(emsg, sizeof(emsg), "Fetch failed (%d)", get_code);
            set_sheets_err(emsg);
        }
        return (char *)resp;
    }

    char emsg[48];
    snprintf(emsg, sizeof(emsg), "POST failed (%d)", code);
    set_sheets_err(emsg);
    return NULL;
}

static void sheets_sync_task(void *param)
{
    char *json_payload = (char *)param;
    char *resp = NULL;
    bool ok = false;

    set_sheets_err("");
    Serial.printf("[SH] Task start on core %d, free int=%u, stackHWM=%u\n",
                  (int)xPortGetCoreID(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)uxTaskGetStackHighWaterMark(NULL));

    if (wait_for_wifi_connected()) {
        int code = -1;
        resp = https_post_sheets_follow_302(KNOBBY_SHEETS_URL, json_payload ? json_payload : "{}", &code);
        if (resp && strncmp(resp, "OK|", 3) == 0) {
            ok = true;
            Serial.printf("[SH] Sync response OK, stackHWM=%u\n",
                          (unsigned)uxTaskGetStackHighWaterMark(NULL));
        } else {
            Serial.printf("[SH] Sync failed (HTTP %d, resp=%.48s)\n",
                          code, resp ? resp : "(null)");
            if (resp) {
                set_sheets_err("Bad Apps Script resp");
                heap_caps_free(resp);
                resp = NULL;
            }
        }
    } else {
        Serial.println("[SH] Wi-Fi not connected for Sheets sync");
        set_sheets_err("Wi-Fi timeout");
    }

    if (json_payload) heap_caps_free(json_payload);

    char *old_body = NULL;
    portENTER_CRITICAL(&sf_mux);
    old_body = sheets_done.body;
    sheets_done.ok = ok;
    sheets_done.body = resp;
    sheets_done.pending = true;
    sheets_worker_busy = false;
    portEXIT_CRITICAL(&sf_mux);
    if (old_body != NULL) {
        heap_caps_free(old_body);
    }

    vTaskDelete(NULL);
}

#define MAX_PRECACHE_QUEUE 128
typedef struct {
    bool queued;
    char card_name[COMMANDER_NAME_LEN];
    char explicit_url[SCRYFALL_URL_LEN];
} precache_art_t;
static precache_art_t *precache_q = NULL;
static uint16_t precache_head = 0;
static uint16_t precache_tail = 0;
static volatile int precache_total = 0;
static volatile int precache_done = 0;
static volatile bool precache_running = false;

/* ---------- Public API ---------- */

void knobby_scryfall_init(void)
{
    if (precache_q == NULL) {
        precache_q = (precache_art_t *)heap_caps_calloc(
            MAX_PRECACHE_QUEUE, sizeof(precache_art_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    spiffs_ready = SPIFFS.begin(true);
    if (!spiffs_ready) {
        Serial.println("[SF] SPIFFS mount failed");
    }
    WiFi.persistent(false);
    WiFi.mode(WIFI_OFF);
}

/* Chunked, internal-RAM bounce-buffered atomic SPIFFS write (safe when data lives in PSRAM). */
bool knobby_spiffs_save_db(const void *data, size_t len)
{
    if (!spiffs_ready || data == NULL || len == 0) return false;
    File f = SPIFFS.open("/profiles_db.tmp", FILE_WRITE);
    if (!f) {
        Serial.println("[SPIFFS] Failed to open /profiles_db.tmp for write");
        return false;
    }
    const uint8_t *src_bytes = (const uint8_t *)data;
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        memcpy(bounce, src_bytes + off, n);
        size_t w = f.write(bounce, n);
        if (w != n) {
            f.close();
            SPIFFS.remove("/profiles_db.tmp");
            Serial.printf("[SPIFFS] Short write at %u/%u\n", (unsigned)off, (unsigned)len);
            return false;
        }
        off += n;
        vTaskDelay(1);
    }
    f.flush();
    f.close();
    if (SPIFFS.exists("/profiles_db.bin")) {
        SPIFFS.remove("/profiles_db.bin");
    }
    if (!SPIFFS.rename("/profiles_db.tmp", "/profiles_db.bin")) {
        Serial.println("[SPIFFS] Rename /profiles_db.tmp -> /profiles_db.bin failed");
        return false;
    }
    return true;
}

/* Chunked, internal-RAM bounce-buffered SPIFFS read (safe when data lives in PSRAM). */
bool knobby_spiffs_load_db(void *data, size_t len)
{
    if (!spiffs_ready || data == NULL || len == 0) return false;
    if (!SPIFFS.exists("/profiles_db.bin")) return false;
    File f = SPIFFS.open("/profiles_db.bin", FILE_READ);
    if (!f) return false;
    uint8_t *dst_bytes = (uint8_t *)data;
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        size_t r = f.read(bounce, n);
        if (r == 0) break;
        memcpy(dst_bytes + off, bounce, r);
        off += r;
        if (r < n) break;
    }
    f.close();
    return off == len;
}

bool knobby_spiffs_save_wifi(const void *data, size_t len)
{
    if (!spiffs_ready || data == NULL || len == 0) return false;
    File f = SPIFFS.open("/wifi_creds.bin", FILE_WRITE);
    if (!f) return false;
    size_t wrote = f.write((const uint8_t *)data, len);
    f.close();
    return wrote == len;
}

bool knobby_spiffs_load_wifi(void *data, size_t len)
{
    if (!spiffs_ready || data == NULL || len == 0) return false;
    if (!SPIFFS.exists("/wifi_creds.bin")) return false;
    File f = SPIFFS.open("/wifi_creds.bin", FILE_READ);
    if (!f) return false;
    size_t got = f.read((uint8_t *)data, len);
    f.close();
    return got == len;
}

bool knobby_spiffs_save_file(const char *path, const void *data, size_t len)
{
    if (!spiffs_ready || path == NULL || path[0] != '/' || data == NULL || len == 0) return false;
    char tmp_path[64];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    File f = SPIFFS.open(tmp_path, FILE_WRITE);
    if (!f) return false;
    const uint8_t *src_bytes = (const uint8_t *)data;
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        memcpy(bounce, src_bytes + off, n);
        size_t w = f.write(bounce, n);
        if (w != n) {
            f.close();
            SPIFFS.remove(tmp_path);
            return false;
        }
        off += n;
        vTaskDelay(1);
    }
    f.flush();
    f.close();
    if (SPIFFS.exists(path)) {
        SPIFFS.remove(path);
    }
    if (!SPIFFS.rename(tmp_path, path)) {
        SPIFFS.remove(tmp_path);
        return false;
    }
    return true;
}

bool knobby_spiffs_load_file(const char *path, void *data, size_t len)
{
    if (!spiffs_ready || path == NULL || path[0] != '/' || data == NULL || len == 0) return false;
    if (!SPIFFS.exists(path)) return false;
    File f = SPIFFS.open(path, FILE_READ);
    if (!f) return false;
    uint8_t *dst_bytes = (uint8_t *)data;
    uint8_t bounce[1024];
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        size_t r = f.read(bounce, n);
        if (r == 0) break;
        memcpy(dst_bytes + off, bounce, r);
        off += r;
        if (r < n) break;
    }
    f.close();
    return off == len;
}

typedef struct {
    bool queued;
    char card_name[COMMANDER_NAME_LEN];
    char explicit_url[SCRYFALL_URL_LEN];
} queued_art_t;

typedef struct {
    bool queued;
    int seat;
    int max_results;
    char query[64];
} queued_search_t;

static queued_art_t art_queue[MAX_DISPLAY_PLAYERS] = {};
static queued_search_t search_queue = {};



static void precache_art_task(void *param)
{
    art_fetch_job_t *job = (art_fetch_job_t *)param;
    char cache_path[32];
    const char *cache_key = (job->card_name[0] != '\0') ? job->card_name : job->explicit_url;
    snprintf(cache_path, sizeof(cache_path), "/sf_%08lx.jpg", (unsigned long)fnv1a_lower(cache_key));

    if (spiffs_ready && !SPIFFS.exists(cache_path) && wait_for_wifi_connected()) {
        String urls[2];
        int url_count = 0;
        if (job->explicit_url[0] != '\0') {
            urls[url_count++] = String(job->explicit_url);
        }
        if (job->card_name[0] != '\0') {
            String enc = url_encode(job->card_name);
            urls[url_count++] = String("https://api.scryfall.com/cards/named?fuzzy=") +
                                enc + "&format=image&version=art_crop";
        }
        for (int u = 0; u < url_count; u++) {
            int code = -1;
            size_t got_len = 0;
            uint8_t *dl = https_download_bytes(urls[u], SF_MAX_JPEG_BYTES, &got_len, &code, "*/*");
            if (dl && got_len >= 16 && dl[0] == 0xFF && dl[1] == 0xD8) {
                if (spiffs_write_from_psram(cache_path, dl, got_len)) {
                    Serial.printf("[SF] Pre-cached '%s' -> %s (%u bytes)\n",
                                  job->card_name, cache_path, (unsigned)got_len);
                }
                heap_caps_free(dl);
                break;
            }
            if (dl) heap_caps_free(dl);
        }
    }

    portENTER_CRITICAL(&sf_mux);
    precache_done++;
    if (precache_head == precache_tail) {
        precache_running = false;
    }
    sf_worker_busy = false;
    portEXIT_CRITICAL(&sf_mux);
    free(job);
    vTaskDelete(NULL);
}


static void dispatch_next_sf_job(void)
{
    bool launch_search = false;
    queued_search_t sq = {};
    int launch_art_seat = -1;
    queued_art_t aq = {};

    portENTER_CRITICAL(&sf_mux);
    if (!sf_worker_busy && !sheets_worker_busy) {
        if (search_queue.queued) {
            sq = search_queue;
            search_queue.queued = false;
            sf_worker_busy = true;
            launch_search = true;
        } else {
            for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
                if (art_queue[i].queued) {
                    aq = art_queue[i];
                    art_queue[i].queued = false;
                    sf_worker_busy = true;
                    launch_art_seat = i;
                    break;
                }
            }
        }
    }
    portEXIT_CRITICAL(&sf_mux);

    if (launch_search) {
        search_job_t *job = (search_job_t *)calloc(1, sizeof(search_job_t));
        if (!job) {
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
            return;
        }
        job->seat = sq.seat;
        job->max_results = sq.max_results;
        snprintf(job->query, sizeof(job->query), "%s", sq.query);
        if (xTaskCreatePinnedToCore(search_cards_task, "sf_srch", 12288, job, 1, NULL, 0) != pdPASS) {
            free(job);
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
        }
        return;
    }

    if (launch_art_seat >= 0) {
        art_fetch_job_t *job = (art_fetch_job_t *)calloc(1, sizeof(art_fetch_job_t));
        if (!job) {
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
            return;
        }
        job->seat = launch_art_seat;
        snprintf(job->card_name, sizeof(job->card_name), "%s", aq.card_name);
        snprintf(job->explicit_url, sizeof(job->explicit_url), "%s", aq.explicit_url);
        if (xTaskCreatePinnedToCore(art_fetch_task, "sf_art", 20480, job, 1, NULL, 0) != pdPASS) {
            free(job);
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
        }
        return;
    }

    /* Background SPIFFS pre-cache when foreground queues are idle */
    bool launch_pre = false;
    precache_art_t pq = {};
    portENTER_CRITICAL(&sf_mux);
    if (precache_q != NULL && !sf_worker_busy && !sheets_worker_busy && precache_head != precache_tail) {
        pq = precache_q[precache_head];
        precache_q[precache_head].queued = false;
        precache_head = (uint16_t)((precache_head + 1U) % MAX_PRECACHE_QUEUE);
        if (pq.queued) {
            sf_worker_busy = true;
            launch_pre = true;
        }
    }
    portEXIT_CRITICAL(&sf_mux);

    if (launch_pre) {
        art_fetch_job_t *job = (art_fetch_job_t *)calloc(1, sizeof(art_fetch_job_t));
        if (!job) {
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
            return;
        }
        job->seat = -1;
        snprintf(job->card_name, sizeof(job->card_name), "%s", pq.card_name);
        snprintf(job->explicit_url, sizeof(job->explicit_url), "%s", pq.explicit_url);
        if (xTaskCreatePinnedToCore(precache_art_task, "sf_pre", 14336, job, 1, NULL, 0) != pdPASS) {
            free(job);
            portENTER_CRITICAL(&sf_mux);
            sf_worker_busy = false;
            portEXIT_CRITICAL(&sf_mux);
        }
    }
}

bool knobby_scryfall_busy(void)
{
    if (sf_worker_busy || sheets_worker_busy || boot_wifi_busy || search_queue.queued || precache_head != precache_tail) return true;
    for (int i = 0; i < MAX_DISPLAY_PLAYERS; i++) {
        if (art_queue[i].queued) return true;
    }
    return false;
}

void knobby_scryfall_process(void)
{
    /* Drain completed art fetch */
    sf_art_done_t a = {};
    portENTER_CRITICAL(&sf_mux);
    if (art_done.pending) {
        a = art_done;
        art_done.pending = false;
        art_done.rgb565 = NULL;
    }
    portEXIT_CRITICAL(&sf_mux);

    if (a.pending) {
        if (!a.error && a.rgb565 != NULL) {
            Serial.printf("[SF] Applying art to seat %d (%s)\n", a.seat, a.name);
            knobby_on_scryfall_art_rgb565(a.seat, a.name, a.url, a.color_idx,
                                          a.rgb565, SF_ART_W, SF_ART_H);
            heap_caps_free(a.rgb565);
        } else {
            Serial.printf("[SF] Art fetch failed for seat %d (%s)\n", a.seat, a.name);
            if (a.rgb565) heap_caps_free(a.rgb565);
            knobby_on_scryfall_error(a.seat);
        }
    }

    /* Drain completed card search */
    sf_search_done_t s = {};
    portENTER_CRITICAL(&sf_mux);
    if (search_done.pending) {
        s = search_done;
        search_done.pending = false;
    }
    portEXIT_CRITICAL(&sf_mux);

    if (s.pending) {
        knobby_on_scryfall_results_begin(s.seat);
        for (int i = 0; i < s.count; i++) {
            knobby_on_scryfall_result_item(s.seat, s.items[i].name,
                                           s.items[i].identity,
                                           s.items[i].url,
                                           s.items[i].color_idx);
        }
        knobby_on_scryfall_results_done(s.seat, s.count);
    }

    /* Drain completed Google Sheets sync */
    sf_sheets_done_t sh = {};
    portENTER_CRITICAL(&sf_mux);
    if (sheets_done.pending) {
        sh = sheets_done;
        sheets_done.pending = false;
        sheets_done.body = NULL;
    }
    portEXIT_CRITICAL(&sf_mux);

    if (sh.pending) {
        knobby_on_sheets_sync_done(sh.ok, sh.body);
        if (sh.body) heap_caps_free(sh.body);
    }

    /* Drain completed boot Wi-Fi auto-connect */
    sf_boot_wifi_done_t bw = {};
    portENTER_CRITICAL(&sf_mux);
    if (boot_wifi_done.pending) {
        bw = boot_wifi_done;
        boot_wifi_done.pending = false;
    }
    portEXIT_CRITICAL(&sf_mux);

    if (bw.pending) {
        knobby_on_boot_wifi_done(bw.connected, bw.ssid, bw.pass);
    }

    /* Advance boot sync even if user navigated off Game Select */
    profiles_boot_sync_tick();

    /* Safely power down Wi-Fi once any in-flight TLS/Wi-Fi worker completes */
    if (wifi_off_pending && !sf_worker_busy && !sheets_worker_busy && !boot_wifi_busy) {
        wifi_off_pending = false;
        if (!knobby_net_active()) {
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
        }
        return;
    }

    /* Start next queued job if worker is idle */
    dispatch_next_sf_job();

    /* If STA stays manually connected with no active radio job, allow modem sleep */
    if (WiFi.getMode() == WIFI_STA && WiFi.status() == WL_CONNECTED &&
        !sf_worker_busy && !sheets_worker_busy && !boot_wifi_busy &&
        !knobby_net_active() && !knobby_ota_is_active() && !knobby_web_bridge_is_active()) {
        if (!WiFi.getSleep()) {
            WiFi.setSleep(true);
        }
    }
}

/* ---------- Wi-Fi C Bridges (shared Arduino WiFi state machine) ---------- */

static bool ensure_sta_started(uint32_t timeout_ms)
{
    WiFi.persistent(false);
    if (WiFi.getMode() != WIFI_STA) {
        WiFi.mode(WIFI_STA);
        WiFi.setTxPower(WIFI_POWER_19_5dBm);
    }
    uint32_t t0 = millis();
    while (!WiFi.STA.started() && (millis() - t0) < timeout_ms) {
        delay(25);
    }
    WiFi.setSleep(false);
    return WiFi.STA.started();
}

void knobby_wifi_set_enabled_esp(bool enabled, const char *ssid, const char *pass)
{
    if (!enabled) {
        /* Cancel pending background precache & boot auto-connect items */
        boot_wifi_cancel = true;
        portENTER_CRITICAL(&sf_mux);
        precache_head = precache_tail;
        precache_running = false;
        bool worker_running = (sf_worker_busy || sheets_worker_busy || boot_wifi_busy);
        portEXIT_CRITICAL(&sf_mux);
        if (worker_running) {
            /* Defer WiFi.mode(WIFI_OFF) until the active Core 0 task finishes */
            wifi_off_pending = true;
            return;
        }
        wifi_off_pending = false;
        if (!knobby_net_active()) {
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
        }
        return;
    }
    wifi_off_pending = false;
    if (!ensure_sta_started(1500)) return;
    if (ssid && ssid[0] != '\0') {
        WiFi.begin(ssid, pass ? pass : "");
    }
}

void knobby_wifi_connect_esp(const char *ssid, const char *pass)
{
    boot_wifi_cancel = true;
    wifi_off_pending = false;
    if (!ensure_sta_started(1500)) return;
    if (WiFi.status() == WL_CONNECTED) {
        WiFi.disconnect(false);
        delay(100);
    }
    if (ssid && ssid[0] != '\0') {
        WiFi.begin(ssid, pass ? pass : "");
    }
}

typedef struct {
    int count;
    knobby_wifi_cred_t creds[8];
} boot_wifi_req_t;

static void boot_wifi_task(void *arg)
{
    boot_wifi_req_t *req = (boot_wifi_req_t *)arg;
    bool connected = false;
    char matched_ssid[33] = {0};
    char matched_pass[65] = {0};

    if (req != NULL && req->count > 0 && !boot_wifi_cancel && !knobby_net_active()) {
        boot_wifi_stage = 1; /* scanning */
        if (ensure_sta_started(1500) && !boot_wifi_cancel && !knobby_net_active()) {
            /* Scan visible APs and rank saved credentials by strongest RSSI */
            int cand_idx[8];
            int cand_rssi[8];
            int cand_count = 0;

            WiFi.scanDelete();
            int n = WiFi.scanNetworks(false, false);
            Serial.printf("[BOOT-WIFI] Scan found %d APs (saved=%d)\n", n, req->count);
            if (n > 0) {
                for (int i = 0; i < n; i++) {
                    String ap_ssid = WiFi.SSID(i);
                    if (ap_ssid.length() == 0) continue;
                    int rssi = WiFi.RSSI(i);
                    for (int s = 0; s < req->count; s++) {
                        if (strcmp(req->creds[s].ssid, ap_ssid.c_str()) == 0) {
                            int existing = -1;
                            for (int c = 0; c < cand_count; c++) {
                                if (cand_idx[c] == s) { existing = c; break; }
                            }
                            if (existing >= 0) {
                                if (rssi > cand_rssi[existing]) cand_rssi[existing] = rssi;
                            } else if (cand_count < 8) {
                                cand_idx[cand_count] = s;
                                cand_rssi[cand_count] = rssi;
                                cand_count++;
                            }
                            break;
                        }
                    }
                }
                WiFi.scanDelete();
                /* Sort matched known networks by strongest RSSI descending */
                for (int a = 0; a < cand_count; a++) {
                    for (int b = a + 1; b < cand_count; b++) {
                        if (cand_rssi[b] > cand_rssi[a]) {
                            int ti = cand_idx[a]; cand_idx[a] = cand_idx[b]; cand_idx[b] = ti;
                            int tr = cand_rssi[a]; cand_rssi[a] = cand_rssi[b]; cand_rssi[b] = tr;
                        }
                    }
                }
            }

            /* Fallback for hidden SSIDs or transient scan miss: try most-recent saved SSID */
            if (cand_count == 0 && req->creds[0].ssid[0] != '\0') {
                cand_idx[0] = 0;
                cand_rssi[0] = -100;
                cand_count = 1;
            }

            boot_wifi_stage = 2; /* connecting */
            int max_tries = (cand_count > 3) ? 3 : cand_count;
            for (int c = 0; c < max_tries && !connected && !boot_wifi_cancel && !knobby_net_active(); c++) {
                const knobby_wifi_cred_t *cr = &req->creds[cand_idx[c]];
                if (cr->ssid[0] == '\0') continue;
                Serial.printf("[BOOT-WIFI] Trying '%s' (rssi=%d)...\n", cr->ssid, cand_rssi[c]);
                WiFi.disconnect(false);
                vTaskDelay(pdMS_TO_TICKS(100));
                WiFi.begin(cr->ssid, cr->pass);
                uint32_t t0 = millis();
                while ((millis() - t0) < 9000UL && !boot_wifi_cancel && !knobby_net_active()) {
                    if (WiFi.status() == WL_CONNECTED) {
                        connected = true;
                        snprintf(matched_ssid, sizeof(matched_ssid), "%s", cr->ssid);
                        snprintf(matched_pass, sizeof(matched_pass), "%s", cr->pass);
                        Serial.printf("[BOOT-WIFI] Connected to '%s' (%s)\n",
                                      matched_ssid, WiFi.localIP().toString().c_str());
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(200));
                }
            }
        }
    }

    if (!connected && !knobby_net_active()) {
        Serial.println("[BOOT-WIFI] No known network connected; radio OFF");
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
    }

    if (req) heap_caps_free(req);

    portENTER_CRITICAL(&sf_mux);
    boot_wifi_stage = 0;
    boot_wifi_busy = false;
    boot_wifi_done.connected = connected;
    snprintf(boot_wifi_done.ssid, sizeof(boot_wifi_done.ssid), "%s", matched_ssid);
    snprintf(boot_wifi_done.pass, sizeof(boot_wifi_done.pass), "%s", matched_pass);
    boot_wifi_done.pending = true;
    portEXIT_CRITICAL(&sf_mux);

    vTaskDelete(NULL);
}

bool knobby_wifi_boot_autoconnect_esp(const knobby_wifi_cred_t *creds, int count)
{
    if (!creds || count <= 0 || knobby_net_active()) return false;
    portENTER_CRITICAL(&sf_mux);
    if (boot_wifi_busy) {
        portEXIT_CRITICAL(&sf_mux);
        return false;
    }
    boot_wifi_busy = true;
    boot_wifi_cancel = false;
    boot_wifi_stage = 1;
    boot_wifi_done.pending = false;
    portEXIT_CRITICAL(&sf_mux);

    boot_wifi_req_t *req = (boot_wifi_req_t *)heap_caps_malloc(sizeof(boot_wifi_req_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!req) {
        portENTER_CRITICAL(&sf_mux);
        boot_wifi_busy = false;
        boot_wifi_stage = 0;
        portEXIT_CRITICAL(&sf_mux);
        return false;
    }
    memset(req, 0, sizeof(*req));
    req->count = (count > 8) ? 8 : count;
    for (int i = 0; i < req->count; i++) {
        req->creds[i] = creds[i];
    }

    if (xTaskCreatePinnedToCore(boot_wifi_task, "boot_wifi", 4096, req, 1, NULL, 0) != pdPASS) {
        heap_caps_free(req);
        portENTER_CRITICAL(&sf_mux);
        boot_wifi_busy = false;
        boot_wifi_stage = 0;
        portEXIT_CRITICAL(&sf_mux);
        return false;
    }
    return true;
}

int knobby_wifi_boot_stage_esp(void)
{
    return boot_wifi_stage;
}

void knobby_wifi_boot_cancel_esp(void)
{
    boot_wifi_cancel = true;
}

int knobby_wifi_scan_esp(knobby_wifi_ap_t *out, int max_aps)
{
    if (!out || max_aps <= 0) return 0;
    if (!ensure_sta_started(1500)) {
        Serial.println("[SF] STA failed to start");
        return -2;
    }
    if (WiFi.status() == WL_CONNECTED) {
        /* Safe to scan while connected */
    }
    WiFi.scanDelete();
    int n = WiFi.scanNetworks(false, true);
    if (n < 0) {
        /* Fallback: direct ESP-IDF blocking scan */
        wifi_scan_config_t cfg = {};
        cfg.show_hidden = true;
        esp_err_t err = esp_wifi_scan_start(&cfg, true);
        Serial.printf("[SF] IDF scan fallback err=%d\n", (int)err);
        if (err == ESP_OK) {
            uint16_t ap_num = (uint16_t)max_aps;
            wifi_ap_record_t recs[16];
            if (ap_num > 16) ap_num = 16;
            if (esp_wifi_scan_get_ap_records(&ap_num, recs) == ESP_OK) {
                int count = 0;
                for (int i = 0; i < (int)ap_num && count < max_aps; i++) {
                    const char *s = (const char *)recs[i].ssid;
                    if (!s[0]) continue;
                    snprintf(out[count].ssid, sizeof(out[count].ssid), "%s", s);
                    out[count].rssi = recs[i].rssi;
                    out[count].open_net = (recs[i].authmode == WIFI_AUTH_OPEN);
                    count++;
                }
                return count;
            }
        }
        return n;
    }
    Serial.printf("[SF] Wi-Fi scan returned %d networks\n", n);
    int count = 0;
    for (int i = 0; i < n && count < max_aps; i++) {
        String s = WiFi.SSID(i);
        if (s.length() == 0) continue;
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (strcmp(out[j].ssid, s.c_str()) == 0) { dup = true; break; }
        }
        if (dup) continue;
        snprintf(out[count].ssid, sizeof(out[count].ssid), "%s", s.c_str());
        out[count].rssi = (int8_t)WiFi.RSSI(i);
        out[count].open_net = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
        count++;
    }
    WiFi.scanDelete();
    return count;
}

bool knobby_wifi_is_connected_esp(void)
{
    return WiFi.status() == WL_CONNECTED;
}

int knobby_wifi_status_esp(void)
{
    return (int)WiFi.status();
}

void knobby_wifi_ip_esp(char *out, int out_len)
{
    if (!out || out_len <= 0) return;
    if (WiFi.status() == WL_CONNECTED) {
        snprintf(out, (size_t)out_len, "%s", WiFi.localIP().toString().c_str());
    } else {
        out[0] = '\0';
    }
}

void knobby_scryfall_fetch_art_esp(int seat, const char *card_name, const char *explicit_url)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return;
    portENTER_CRITICAL(&sf_mux);
    art_queue[seat].queued = true;
    snprintf(art_queue[seat].card_name, sizeof(art_queue[seat].card_name), "%s", card_name ? card_name : "");
    snprintf(art_queue[seat].explicit_url, sizeof(art_queue[seat].explicit_url), "%s", explicit_url ? explicit_url : "");
    portEXIT_CRITICAL(&sf_mux);
    dispatch_next_sf_job();
}

void knobby_scryfall_search_esp(int seat, const char *query, int max_results)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS || !query || !query[0]) return;
    portENTER_CRITICAL(&sf_mux);
    search_queue.queued = true;
    search_queue.seat = seat;
    search_queue.max_results = (max_results > MAX_SCRYFALL_RESULTS) ? MAX_SCRYFALL_RESULTS : max_results;
    snprintf(search_queue.query, sizeof(search_queue.query), "%s", query);
    portEXIT_CRITICAL(&sf_mux);
    dispatch_next_sf_job();
}


void knobby_scryfall_precache_art_esp(const char *card_name, const char *explicit_url)
{
    if (!card_name || !card_name[0] || precache_q == NULL) return;
    if (knobby_art_is_cached(card_name)) return;
    portENTER_CRITICAL(&sf_mux);
    /* Avoid duplicates already in queue */
    for (uint16_t i = precache_head; i != precache_tail; i = (uint16_t)((i + 1U) % MAX_PRECACHE_QUEUE)) {
        if (precache_q[i].queued && strcasecmp(precache_q[i].card_name, card_name) == 0) {
            portEXIT_CRITICAL(&sf_mux);
            return;
        }
    }
    if (!precache_running && precache_head == precache_tail) {
        precache_total = 0;
        precache_done = 0;
    }
    uint16_t next_tail = (uint16_t)((precache_tail + 1U) % MAX_PRECACHE_QUEUE);
    if (next_tail != precache_head) {
        precache_q[precache_tail].queued = true;
        snprintf(precache_q[precache_tail].card_name, sizeof(precache_q[precache_tail].card_name), "%s", card_name);
        snprintf(precache_q[precache_tail].explicit_url, sizeof(precache_q[precache_tail].explicit_url), "%s", explicit_url ? explicit_url : "");
        precache_tail = next_tail;
        precache_total++;
        precache_running = true;
    }
    portEXIT_CRITICAL(&sf_mux);
    dispatch_next_sf_job();
}


void knobby_scryfall_get_precache_progress(int *done, int *total, bool *active)
{
    portENTER_CRITICAL(&sf_mux);
    if (done) *done = precache_done;
    if (total) *total = precache_total;
    if (active) *active = (precache_running || precache_head != precache_tail);
    portEXIT_CRITICAL(&sf_mux);
}

bool knobby_sheets_has_url(void)
{
    return (KNOBBY_SHEETS_URL[0] != '\0');
}

void knobby_sheets_last_error(char *out, int out_len)
{
    if (!out || out_len <= 0) return;
    portENTER_CRITICAL(&sf_mux);
    snprintf(out, (size_t)out_len, "%s", sheets_err_msg);
    portEXIT_CRITICAL(&sf_mux);
}

bool knobby_sheets_sync_esp(const char *json_payload)
{
    if (!knobby_sheets_has_url()) {
        set_sheets_err("No Sheets URL");
        return false;
    }
    portENTER_CRITICAL(&sf_mux);
    bool busy = (sheets_worker_busy || sf_worker_busy);
    if (!busy) sheets_worker_busy = true;
    portEXIT_CRITICAL(&sf_mux);
    if (busy) {
        set_sheets_err("Network busy");
        return false;
    }

    size_t len = json_payload ? strlen(json_payload) : 2;
    char *copy = (char *)heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!copy) {
        portENTER_CRITICAL(&sf_mux);
        sheets_worker_busy = false;
        portEXIT_CRITICAL(&sf_mux);
        set_sheets_err("PSRAM alloc failed");
        return false;
    }
    if (json_payload) memcpy(copy, json_payload, len + 1);
    else memcpy(copy, "{}", 3);

    /* 12 KB stack on Core 0: matches search_cards_task, saves 12 KB internal DRAM vs 24 KB,
       and keeps CPU-bound TLS handshake off Core 1 (LVGL + QSPI LCD flush). */
    if (xTaskCreatePinnedToCore(sheets_sync_task, "sf_sheet", 12288, copy, 1, NULL, 0) != pdPASS) {
        heap_caps_free(copy);
        portENTER_CRITICAL(&sf_mux);
        sheets_worker_busy = false;
        portEXIT_CRITICAL(&sf_mux);
        set_sheets_err("Task create failed");
        return false;
    }
    return true;
}

/* ---------- Offline SPIFFS Art Cache & ESP-NOW Art Relay Helpers ---------- */

uint32_t knobby_art_hash(const char *card_name)
{
    return fnv1a_lower(card_name ? card_name : "");
}

bool knobby_art_is_cached(const char *card_name)
{
    if (!spiffs_ready || !card_name || !card_name[0]) return false;
    char cache_path[32];
    snprintf(cache_path, sizeof(cache_path), "/sf_%08lx.jpg",
             (unsigned long)fnv1a_lower(card_name));
    return SPIFFS.exists(cache_path);
}

uint8_t *knobby_art_read_cached_jpeg(uint32_t art_hash, size_t *out_len)
{
    if (out_len) *out_len = 0;
    if (!spiffs_ready || art_hash == 0) return NULL;
    char cache_path[32];
    snprintf(cache_path, sizeof(cache_path), "/sf_%08lx.jpg", (unsigned long)art_hash);
    if (!SPIFFS.exists(cache_path)) return NULL;

    return spiffs_read_to_psram(cache_path, out_len);
}

void knobby_art_free_buf(void *p)
{
    if (p) heap_caps_free(p);
}

bool knobby_art_store_and_decode_jpeg(int seat, const char *card_name,
                                      const uint8_t *jpg, size_t jpg_len)
{
    if (seat < 0 || seat >= MAX_DISPLAY_PLAYERS) return false;
    if (!card_name || !card_name[0] || !jpg || jpg_len < 16) return false;
    if (jpg[0] != 0xFF || jpg[1] != 0xD8) return false;

    uint16_t *pixels = decode_jpeg_to_artcrop(jpg, jpg_len);
    if (!pixels) return false;

    if (spiffs_ready) {
        char cache_path[32];
        snprintf(cache_path, sizeof(cache_path), "/sf_%08lx.jpg",
                 (unsigned long)fnv1a_lower(card_name));
        if (spiffs_write_from_psram(cache_path, jpg, jpg_len)) {
            Serial.printf("[SF] Cached ESP-NOW art %s (%u bytes)\n",
                          cache_path, (unsigned)jpg_len);
        }
    }

    knobby_on_scryfall_art_rgb565(seat, card_name, "",
                                  player_commander_color[seat],
                                  pixels, SF_ART_W, SF_ART_H);
    heap_caps_free(pixels);
    return true;
}
