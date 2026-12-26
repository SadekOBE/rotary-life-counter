#ifndef KNOBBY_HAPTICS_H
#define KNOBBY_HAPTICS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HAPTIC_TICK = 0,            /* Subtle sharp tick for knob turns & menu scrolling */
    HAPTIC_TICK_FIRM,           /* Firmer pulse during accelerated +-5 knob spin */
    HAPTIC_TURN_PASS,           /* Crisp buzz on turn pass */
    HAPTIC_LOW_CLOCK,           /* 5-second warning pulse during final minute */
    HAPTIC_HOURGLASS_BREAK,     /* Crack + buzz when Blitz hourglass breaks (+30s) */
    HAPTIC_LETHAL_CMDR,         /* Heavy double buzz on lethal 21 commander damage */
    HAPTIC_ELIMINATED,          /* Long buzz on Blitz timeout elimination */
    HAPTIC_VICTORY              /* Rhythmic celebratory buzz on match win */
} haptic_pattern_t;

void knobby_haptics_init(void);
void knobby_haptics_play(haptic_pattern_t pattern);
void knobby_haptics_sleep(void);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_HAPTICS_H */
