#ifndef _KNOBBY_SCRYFALL_H
#define _KNOBBY_SCRYFALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open_net;
} knobby_wifi_ap_t;

/* Firmware-only ESP32-S3 Wi-Fi + Scryfall HTTPS/JPEG engine. */
void knobby_scryfall_init(void);
void knobby_scryfall_process(void);
bool knobby_scryfall_busy(void);

typedef struct {
    char ssid[33];
    char pass[65];
} knobby_wifi_cred_t;

/* C bridges called by src/profiles.c on ESP32 hardware. */
void knobby_wifi_set_enabled_esp(bool enabled, const char *ssid, const char *pass);
void knobby_wifi_connect_esp(const char *ssid, const char *pass);
int  knobby_wifi_scan_esp(knobby_wifi_ap_t *out, int max_aps);
bool knobby_wifi_is_connected_esp(void);
int  knobby_wifi_status_esp(void);
void knobby_wifi_ip_esp(char *out, int out_len);
bool knobby_wifi_boot_autoconnect_esp(const knobby_wifi_cred_t *creds, int count);
int  knobby_wifi_boot_stage_esp(void); /* 0=idle, 1=scanning, 2=connecting */
void knobby_wifi_boot_cancel_esp(void);
void knobby_on_boot_wifi_done(bool connected, const char *ssid, const char *pass);

/* Reliable SPIFFS binary persistence for profiles_db_t. */
bool knobby_spiffs_save_db(const void *data, size_t len);
bool knobby_spiffs_load_db(void *data, size_t len);
bool knobby_spiffs_save_wifi(const void *data, size_t len);
bool knobby_spiffs_load_wifi(void *data, size_t len);
bool knobby_spiffs_save_file(const char *path, const void *data, size_t len);
bool knobby_spiffs_load_file(const char *path, void *data, size_t len);

void knobby_scryfall_fetch_art_esp(int seat, const char *card_name, const char *explicit_url);
void knobby_scryfall_search_esp(int seat, const char *query, int max_results);
void knobby_scryfall_precache_art_esp(const char *card_name, const char *explicit_url);
void knobby_scryfall_get_precache_progress(int *done, int *total, bool *active);

/* Offline SPIFFS art cache & ESP-NOW commander art relay helpers. */
uint32_t knobby_art_hash(const char *card_name);
bool     knobby_art_is_cached(const char *card_name);
uint8_t *knobby_art_read_cached_jpeg(uint32_t art_hash, size_t *out_len);
void     knobby_art_free_buf(void *p);
bool     knobby_art_store_and_decode_jpeg(int seat, const char *card_name,
                                          const uint8_t *jpg, size_t jpg_len);

/* Callbacks implemented in src/profiles.c (invoked on main LVGL task). */
void knobby_on_scryfall_art_rgb565(int seat, const char *name_ptr,
                                   const char *url_ptr, int color_idx,
                                   const uint16_t *rgb565_ptr, int w, int h);
void knobby_on_scryfall_error(int seat);
void knobby_on_scryfall_results_begin(int seat);
void knobby_on_scryfall_result_item(int seat, const char *name_ptr,
                                    const char *id_ptr, const char *url_ptr,
                                    int color_idx);
void knobby_on_scryfall_results_done(int seat, int total_found);

/* Two-way Google Sheets match & overall stats sync */
bool knobby_sheets_has_url(void);
bool knobby_sheets_sync_esp(const char *json_payload);
void knobby_sheets_last_error(char *out, int out_len);
void knobby_on_sheets_sync_done(bool ok, const char *response_text);

#ifdef __cplusplus
}
#endif

#endif /* _KNOBBY_SCRYFALL_H */
