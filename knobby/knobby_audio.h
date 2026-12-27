#ifndef KNOBBY_AUDIO_H
#define KNOBBY_AUDIO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SFX_TURN_PASS    = 0,  /* 5ASaveTing.wav     — player passes turn */
    SFX_TURN_MINE    = 0,  /* alias for SFX_TURN_PASS */
    SFX_DAMAGE       = 1,  /* 15Bolt3.wav        — player takes damage */
    SFX_MENU_NAV     = 2,  /* 1BItemMenuItng.wav — dial scroll / menu item press */
    SFX_LIFE_GAIN    = 3,  /* 02WhiteMagic.wav   — player gains life during their turn */
    SFX_PLAYER_DEATH = 4,  /* CDKefkaLaugh.wav   — player dies in a match */
    SFX_CLOCK_TICK   = 5,  /* Synthesized crisp 1 Hz overtime clock tick */
} knobby_sfx_t;

void knobby_audio_init(void);
void knobby_audio_play(int sfx);
bool knobby_audio_is_active(void);
void knobby_audio_set_volume(int percent);
int  knobby_audio_get_volume(void);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_AUDIO_H */
