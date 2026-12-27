#ifndef KNOBBY_LEDS_H
#define KNOBBY_LEDS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Zero-dependency WS2812 13-LED ring driver for JC3636K718C_I (GPIO0).
 * Safely no-ops on JC3636K518 (where board->led_pin < 0). */
void knobby_leds_init(void);
void knobby_leds_off(void);
void knobby_leds_set_all_rgb(uint8_t r, uint8_t g, uint8_t b);
void knobby_leds_update_match(int active_player,
                              int local_seat,
                              int player_count,
                              bool roulette_active,
                              bool roulette_linger,
                              bool low_clock,
                              bool in_match);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_LEDS_H */
