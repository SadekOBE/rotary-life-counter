/* Native ESP32-S3 RMT WS2812B 13-LED ring driver for JC3636K718C_I (GPIO0).
 * Uses ESP32 Arduino Core 3.x built-in rmtInit/rmtWrite — zero external libraries.
 * Default brightness: 15% (38/255). In multi-knob mode, illuminates ONLY on the
 * local player's active turn (and off on all other players' turns). */

#include <Arduino.h>
#include <string.h>
#include "board_detect.h"
#include "knobby_leds.h"

#define KNOBBY_LED_MAX_COUNT      16
#define KNOBBY_LED_BRIGHTNESS_PCT 15  /* 15% default brightness (~38/255) */

static int  led_gpio = -1;
static int  led_num  = 0;
static bool led_ready = false;
static uint32_t last_frame_hash = 0xFFFFFFFFu;
static rmt_data_t rmt_buf[KNOBBY_LED_MAX_COUNT * 24];

static void encode_byte_rmt(uint8_t byte_val, rmt_data_t *dst)
{
    /* 10 MHz RMT clock -> 100 ns per tick:
       WS2812B '1' = 800ns high, 400ns low; '0' = 400ns high, 800ns low. */
    for (int bit = 7; bit >= 0; bit--) {
        bool one = ((byte_val >> bit) & 1u) != 0;
        dst->level0    = 1;
        dst->duration0 = one ? 8 : 4;
        dst->level1    = 0;
        dst->duration1 = one ? 4 : 8;
        dst++;
    }
}

static void leds_push_rgb(const uint8_t rgb[][3], int count)
{
    if (!led_ready || led_gpio < 0 || count <= 0) return;
    if (count > KNOBBY_LED_MAX_COUNT) count = KNOBBY_LED_MAX_COUNT;

    /* Hash check avoids redundant RMT transmissions when nothing changed */
    uint32_t h = 2166136261u;
    for (int i = 0; i < count; i++) {
        h = (h ^ rgb[i][0]) * 16777619u;
        h = (h ^ rgb[i][1]) * 16777619u;
        h = (h ^ rgb[i][2]) * 16777619u;
    }
    if (h == last_frame_hash) return;
    last_frame_hash = h;

    for (int i = 0; i < count; i++) {
        /* Scale by 15% brightness and encode in WS2812 GRB wire order */
        uint8_t r = (uint8_t)(((uint16_t)rgb[i][0] * KNOBBY_LED_BRIGHTNESS_PCT) / 100u);
        uint8_t g = (uint8_t)(((uint16_t)rgb[i][1] * KNOBBY_LED_BRIGHTNESS_PCT) / 100u);
        uint8_t b = (uint8_t)(((uint16_t)rgb[i][2] * KNOBBY_LED_BRIGHTNESS_PCT) / 100u);
        rmt_data_t *slot = &rmt_buf[i * 24];
        encode_byte_rmt(g, slot + 0);
        encode_byte_rmt(r, slot + 8);
        encode_byte_rmt(b, slot + 16);
    }

    rmtWrite(led_gpio, rmt_buf, (size_t)count * 24u, RMT_WAIT_FOR_EVER);
}

void knobby_leds_init(void)
{
    led_ready = false;
    led_gpio = -1;
    led_num = 0;
    last_frame_hash = 0xFFFFFFFFu;

    if (board == NULL || board->led_pin < 0 || board->led_count <= 0) {
        return;
    }

    led_gpio = board->led_pin;
    led_num = (board->led_count > KNOBBY_LED_MAX_COUNT) ? KNOBBY_LED_MAX_COUNT : board->led_count;

    if (!rmtInit(led_gpio, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000)) {
        Serial.printf("[LED] rmtInit failed on GPIO%d\n", led_gpio);
        return;
    }

    led_ready = true;
    Serial.printf("[LED] WS2812 ring ready (%d LEDs on GPIO%d, %d%% brightness)\n",
                  led_num, led_gpio, KNOBBY_LED_BRIGHTNESS_PCT);
    knobby_leds_off();
}

void knobby_leds_off(void)
{
    if (!led_ready || led_num <= 0) return;
    uint8_t black[KNOBBY_LED_MAX_COUNT][3];
    memset(black, 0, sizeof(black));
    leds_push_rgb(black, led_num);
}

void knobby_leds_set_all_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!led_ready || led_num <= 0) return;
    uint8_t rgb[KNOBBY_LED_MAX_COUNT][3];
    for (int i = 0; i < led_num; i++) {
        rgb[i][0] = r;
        rgb[i][1] = g;
        rgb[i][2] = b;
    }
    leds_push_rgb(rgb, led_num);
}

void knobby_leds_update_match(int active_player,
                              int local_seat,
                              int player_count,
                              bool roulette_active,
                              bool roulette_linger,
                              bool low_clock,
                              bool in_match)
{
    if (!led_ready || led_num <= 0) return;

    uint8_t rgb[KNOBBY_LED_MAX_COUNT][3];
    memset(rgb, 0, sizeof(rgb));

    if (!in_match || active_player < 0 || player_count <= 1) {
        leds_push_rgb(rgb, led_num);
        return;
    }

    /* Color selection:
       - 1-second roulette linger: crisp pure white
       - Low Blitz clock warning: warm crimson red
       - Active turn / roulette spin: FF7 Mako energy emerald-cyan (#24F0BE) */
    uint8_t cr = 0x24, cg = 0xF0, cb = 0xBE;
    if (roulette_linger) {
        cr = 0xFF; cg = 0xFF; cb = 0xFF;
    } else if (!roulette_active && low_clock) {
        cr = 0xFF; cg = 0x3B; cb = 0x30;
    }

    if (local_seat >= 0) {
        /* Multi-knob mode: light up the full ring at 15% ONLY when it is THIS player's turn */
        if (active_player == local_seat) {
            for (int i = 0; i < led_num; i++) {
                rgb[i][0] = cr;
                rgb[i][1] = cg;
                rgb[i][2] = cb;
            }
        }
        /* Otherwise stay completely OFF */
    } else {
        /* Single-device mode: light a 3-LED arc facing the active seat */
        int center = (active_player * led_num) / player_count;
        for (int off = -1; off <= 1; off++) {
            int idx = (center + off + led_num) % led_num;
            rgb[idx][0] = cr;
            rgb[idx][1] = cg;
            rgb[idx][2] = cb;
        }
    }

    leds_push_rgb(rgb, led_num);
}
