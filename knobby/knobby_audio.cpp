/* Native ESP32-S3 I2S Audio Player for Guition JC3636K718C_I (PCM5100A DAC).
 * Plays embedded 22050 Hz 16-bit mono PCM SFX assets upsampled 2x to 44100 Hz
 * stereo using Arduino-ESP32 Core 3.x built-in <ESP_I2S.h> (zero external libs).
 * Hardware-latches GPIO46 (amp enable) LOW via gpio_hold_en() when idle so
 * light-sleep cycles never produce ticking/clicking noise on the speaker. */

#include <Arduino.h>
#include <ESP_I2S.h>
#include <driver/gpio.h>
#include <string.h>
#include "board_detect.h"
#include "knobby_audio.h"
#include "knobby_sfx_data.h"

#include <math.h>

#define AUDIO_SR            44100
#define AUDIO_CHUNK_SRC     128
#define AUDIO_CHUNK_FRM     (AUDIO_CHUNK_SRC * 2) /* 256 stereo frames @ 44.1 kHz */
#define MENU_SFX_MIN_GAP_MS 45UL
#define SFX_CLOCK_TICK_LEN  662U                  /* ~30 ms @ 22.05 kHz */

static int16_t sfx_clock_tick_pcm[SFX_CLOCK_TICK_LEN];

typedef struct {
    const int16_t *samples;
    size_t         len;
    uint8_t        priority; /* 1=menu/tick, 2=gameplay, 3=death */
} sfx_clip_t;

static const sfx_clip_t sfx_clips[] = {
    /* 0: SFX_TURN_PASS    */ { sfx_turn_pass_pcm,    SFX_TURN_PASS_PCM_LEN,    2 },
    /* 1: SFX_DAMAGE       */ { sfx_damage_pcm,       SFX_DAMAGE_PCM_LEN,       2 },
    /* 2: SFX_MENU_NAV     */ { sfx_menu_nav_pcm,     SFX_MENU_NAV_PCM_LEN,     1 },
    /* 3: SFX_LIFE_GAIN    */ { sfx_life_gain_pcm,    SFX_LIFE_GAIN_PCM_LEN,    2 },
    /* 4: SFX_PLAYER_DEATH */ { sfx_player_death_pcm, SFX_PLAYER_DEATH_PCM_LEN, 3 },
    /* 5: SFX_CLOCK_TICK   */ { sfx_clock_tick_pcm,   SFX_CLOCK_TICK_LEN,       1 },
};
static_assert(SFX_TURN_PASS == 0 && SFX_DAMAGE == 1 && SFX_MENU_NAV == 2 &&
              SFX_LIFE_GAIN == 3 && SFX_PLAYER_DEATH == 4 && SFX_CLOCK_TICK == 5,
              "sfx_clips index mismatch");

static const int SFX_CLIP_COUNT = (int)(sizeof(sfx_clips) / sizeof(sfx_clips[0]));

static bool audio_ready = false;
static volatile bool audio_playing = false;
static int  mute_pin = -1;
static TaskHandle_t audio_task_handle = NULL;
static portMUX_TYPE audio_mux = portMUX_INITIALIZER_UNLOCKED;

static volatile int      pending_sfx = -1;
static volatile uint8_t  pending_prio = 0;
static volatile uint32_t pending_seq = 0;
static volatile uint32_t played_seq = 0;
static volatile uint8_t  active_prio = 0;
static uint32_t          last_menu_ms = 0;
static volatile int      audio_volume_pct = 20;

static int16_t pcm_buf[AUDIO_CHUNK_FRM * 2];

static void audio_latch_muted(void)
{
    if (mute_pin >= 0) {
        gpio_hold_dis((gpio_num_t)mute_pin);
        pinMode(mute_pin, OUTPUT);
        digitalWrite(mute_pin, LOW);
        gpio_sleep_sel_dis((gpio_num_t)mute_pin);
        gpio_hold_en((gpio_num_t)mute_pin);
    }
    if (board != NULL) {
        if (board->i2s_bck >= 0)  { pinMode(board->i2s_bck, OUTPUT);  digitalWrite(board->i2s_bck, LOW); }
        if (board->i2s_ws >= 0)   { pinMode(board->i2s_ws, OUTPUT);   digitalWrite(board->i2s_ws, LOW); }
        if (board->i2s_dout >= 0) { pinMode(board->i2s_dout, OUTPUT); digitalWrite(board->i2s_dout, LOW); }
    }
}

static bool has_pending_request(void)
{
    bool pending;
    portENTER_CRITICAL(&audio_mux);
    pending = (pending_seq != played_seq);
    portEXIT_CRITICAL(&audio_mux);
    return pending;
}

static void play_pcm_session(void)
{
    if (!audio_ready || board == NULL) return;

    audio_playing = true;

    I2SClass i2s;
    i2s.setPins(board->i2s_bck, board->i2s_ws, board->i2s_dout, -1);
    if (!i2s.begin(I2S_MODE_STD, AUDIO_SR, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
        Serial.println("[AUDIO] I2S begin failed");
        portENTER_CRITICAL(&audio_mux);
        played_seq = pending_seq;
        active_prio = 0;
        portEXIT_CRITICAL(&audio_mux);
        audio_latch_muted();
        audio_playing = false;
        return;
    }

    /* Prime PCM5100A PLL with ~12 ms of silence while amp is still muted */
    memset(pcm_buf, 0, sizeof(pcm_buf));
    for (int z = 0; z < 2; z++) {
        i2s.write((const uint8_t *)pcm_buf, sizeof(pcm_buf));
    }

    /* Unmute speaker amp cleanly */
    if (mute_pin >= 0) {
        gpio_hold_dis((gpio_num_t)mute_pin);
        pinMode(mute_pin, OUTPUT);
        digitalWrite(mute_pin, HIGH);
        vTaskDelay(pdMS_TO_TICKS(4));
    }

    /* Stay in the active I2S session while chained/preempting SFX arrive
       so rapid dial clicks or overlapping game events never pop the amp. */
    for (;;) {
        int sfx = -1;
        uint32_t seq = 0;
        portENTER_CRITICAL(&audio_mux);
        if (pending_seq != played_seq) {
            sfx = pending_sfx;
            seq = pending_seq;
            played_seq = seq;
            active_prio = (sfx >= 0 && sfx < SFX_CLIP_COUNT) ? sfx_clips[sfx].priority : 0;
        } else {
            active_prio = 0;
        }
        portEXIT_CRITICAL(&audio_mux);

        if (sfx < 0 || sfx >= SFX_CLIP_COUNT) {
            break;
        }

        const int16_t *samples = sfx_clips[sfx].samples;
        const size_t total_src = sfx_clips[sfx].len;
        int16_t last_out = 0;
        bool preempted = false;

        for (size_t idx = 0; idx < total_src; idx += AUDIO_CHUNK_SRC) {
            if (has_pending_request()) {
                preempted = true;
                break;
            }

            size_t count = total_src - idx;
            if (count > AUDIO_CHUNK_SRC) count = AUDIO_CHUNK_SRC;

            int vol = audio_volume_pct;
            if (vol < 0) vol = 0;
            if (vol > 100) vol = 100;

            for (size_t i = 0; i < count; i++) {
                int32_t raw0 = (int32_t)samples[idx + i];
                int32_t raw1 = (idx + i + 1 < total_src) ? (int32_t)samples[idx + i + 1] : 0;
                int16_t s0 = (int16_t)((raw0 * vol) / 100);
                int16_t sm = (int16_t)((((raw0 + raw1) >> 1) * vol) / 100);
                size_t f = i * 2;
                pcm_buf[f * 2 + 0] = s0;
                pcm_buf[f * 2 + 1] = s0;
                pcm_buf[(f + 1) * 2 + 0] = sm;
                pcm_buf[(f + 1) * 2 + 1] = sm;
                last_out = sm;
            }

            i2s.write((const uint8_t *)pcm_buf, count * 2U * 4U);
        }

        /* Fast ~2.9 ms ramp to zero on preemption so switching clips never clicks */
        if (preempted && last_out != 0) {
            const int ramp_frames = 128;
            for (int i = 0; i < ramp_frames; i++) {
                int16_t v = (int16_t)(((int32_t)last_out * (ramp_frames - 1 - i)) / ramp_frames);
                pcm_buf[i * 2 + 0] = v;
                pcm_buf[i * 2 + 1] = v;
            }
            i2s.write((const uint8_t *)pcm_buf, (size_t)ramp_frames * 4U);
        }
    }

    /* Flush ~17 ms of silence before muting to eliminate pop */
    memset(pcm_buf, 0, sizeof(pcm_buf));
    for (int z = 0; z < 3; z++) {
        i2s.write((const uint8_t *)pcm_buf, sizeof(pcm_buf));
    }

    /* Mute speaker amp FIRST, wait 4 ms for amp shutdown, then stop I2S & latch pins LOW */
    if (mute_pin >= 0) {
        digitalWrite(mute_pin, LOW);
        vTaskDelay(pdMS_TO_TICKS(4));
    }

    i2s.end();
    audio_latch_muted();
    audio_playing = false;
}

static void audio_worker_task(void *param)
{
    (void)param;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (has_pending_request()) {
            play_pcm_session();
        }
    }
}

void knobby_audio_init(void)
{
    audio_ready = false;
    audio_playing = false;
    mute_pin = -1;
    audio_task_handle = NULL;
    pending_sfx = -1;
    pending_prio = 0;
    pending_seq = 0;
    played_seq = 0;
    active_prio = 0;
    last_menu_ms = 0;

    if (board == NULL || board->i2s_bck < 0 || board->i2s_ws < 0 || board->i2s_dout < 0) {
        return;
    }

    /* Synthesize crisp 30 ms mechanical clock tick (22.05 kHz mono) */
    for (size_t i = 0; i < SFX_CLOCK_TICK_LEN; i++) {
        float t = (float)i / 22050.0f;
        float env = expf(-t * 170.0f);
        if (i < 16U) env *= (float)i / 16.0f; /* pop-free 0.7 ms attack */
        float wave = 0.65f * sinf(6.2831853f * 1760.0f * t) +
                     0.35f * sinf(6.2831853f * 3520.0f * t);
        int32_t sample = (int32_t)(wave * env * 24000.0f);
        if (sample > 32767) sample = 32767;
        if (sample < -32768) sample = -32768;
        sfx_clock_tick_pcm[i] = (int16_t)sample;
    }

    mute_pin = board->i2s_mute;
    audio_latch_muted();

    if (xTaskCreatePinnedToCore(audio_worker_task, "rlc_sfx", 6144, NULL, 1, &audio_task_handle, 0) != pdPASS) {
        Serial.println("[AUDIO] Worker task create failed");
        audio_task_handle = NULL;
        return;
    }

    audio_ready = true;
    Serial.printf("[AUDIO] PCM5100A ready (5 WAV SFX @ 22.05->44.1 kHz, BCK=%d WS=%d DOUT=%d MUTE=%d)\n",
                  board->i2s_bck, board->i2s_ws, board->i2s_dout, mute_pin);
}

void knobby_audio_play(int sfx)
{
    if (!audio_ready || audio_task_handle == NULL) return;
    if (audio_volume_pct <= 0) return;
    if (sfx < 0 || sfx >= SFX_CLIP_COUNT) return;

    const uint8_t new_prio = sfx_clips[sfx].priority;
    const uint32_t now_ms = millis();
    bool notify = false;

    portENTER_CRITICAL(&audio_mux);
    if (sfx == SFX_MENU_NAV) {
        if ((audio_playing && active_prio > new_prio) ||
            (pending_seq != played_seq && pending_prio > new_prio) ||
            ((uint32_t)(now_ms - last_menu_ms) < MENU_SFX_MIN_GAP_MS)) {
            portEXIT_CRITICAL(&audio_mux);
            return;
        }
        last_menu_ms = now_ms;
    } else {
        /* Never let a lower-priority SFX interrupt or overwrite a higher-priority one
           (e.g., SFX_PLAYER_DEATH cannot be cut off by damage/heal/turn-pass). */
        if ((audio_playing && new_prio < active_prio) ||
            (pending_seq != played_seq && new_prio < pending_prio)) {
            portEXIT_CRITICAL(&audio_mux);
            return;
        }
    }

    pending_sfx = sfx;
    pending_prio = new_prio;
    pending_seq = pending_seq + 1U;
    notify = true;
    portEXIT_CRITICAL(&audio_mux);

    if (notify) {
        xTaskNotifyGive(audio_task_handle);
    }
}

bool knobby_audio_is_active(void)
{
    return audio_playing || has_pending_request();
}

void knobby_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    audio_volume_pct = percent;
}

int knobby_audio_get_volume(void)
{
    return audio_volume_pct;
}
