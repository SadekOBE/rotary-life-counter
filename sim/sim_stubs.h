#ifndef _SIM_STUBS_H
#define _SIM_STUBS_H

#include <stdbool.h>
#include <stdint.h>

/* Controllable tick for LVGL — advance with sim_tick_advance() */
uint32_t sim_millis(void);
void sim_tick_advance(uint32_t ms);

/* Fill the event log with 40 random entries (--random-log fixture) */
void sim_populate_random_log(void);

/* Pre-populate the in-memory NVS store before knob_nvs_init() runs.
 * This lets CLI flags control settings that knob_nvs.c reads at init. */
void sim_nvs_preset_i8(const char *key, int8_t value);
void sim_nvs_preset_i16(const char *key, int16_t value);
void sim_nvs_preset_u32(const char *key, uint32_t value);

/* Dual-board hardware selection ("k518" or "k718"). Call before board_detect(). */
int  sim_set_board(const char *name);
bool sim_board_is_k718(void);
void sim_print_hw_summary(void);

/* Controllable battery voltage & USB charging state */
extern float sim_battery_voltage;
extern bool  sim_usb_connected;

/* Controllable OTA update banner for screenshots & testing */
void sim_set_ota_update(const char *label, const char *notes);

/* Simulated K718 WS2812B 13-LED ring state (0 LEDs on K518) */
#define SIM_LED_MAX_COUNT 16
extern int     sim_led_count;
extern uint8_t sim_led_rgb[SIM_LED_MAX_COUNT][3];

/* Simulated K718 PCM5100A I2S speaker audio & dual-board haptics telemetry */
extern int  sim_audio_play_count;
extern int  sim_audio_last_sfx;
extern int  sim_haptic_count;
extern int  sim_haptic_last_pattern;
extern bool sim_verbose_hw;

const char *sim_audio_sfx_name(int sfx);
const char *sim_haptic_pattern_name(int pattern);

/* Physical display rotation (0-3, degrees = value * 90); set via
   display_apply_rotation(), consumed by the sim flush callbacks */
extern int sim_display_rotation;

/* Controllable Phone Join Host bridge demo & Live Phone Mode hooks */
void sim_set_web_bridge_demo(int mode, int clients, const char *ssid, const char *url);
void sim_bridge_enter_live(uint32_t session_id);
int  sim_bridge_apply_snapshot(const uint8_t *buf, uint32_t len);

/* ESP32 attribute macros — empty on desktop */
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif

#endif /* _SIM_STUBS_H */
