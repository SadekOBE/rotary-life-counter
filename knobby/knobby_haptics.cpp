/* Native TI DRV2605 Haptic Motor Driver on JC3636K518 (LRA) & JC3636K718 (ERM).
   Uses DRV2605 onboard hardware waveform ROM on I2C_NUM_0 (addr 0x5A) so
   haptic sequences never block LVGL. */

#include <Arduino.h>
#include "driver/i2c.h"
#include "board_detect.h"
#include "knobby_haptics.h"

#define DRV2605_ADDR          0x5A
#define DRV2605_I2C_PORT      I2C_NUM_0

#define DRV2605_REG_MODE      0x01
#define DRV2605_REG_RTPIN     0x02
#define DRV2605_REG_LIBRARY   0x03
#define DRV2605_REG_WAVESEQ1  0x04
#define DRV2605_REG_GO        0x0C
#define DRV2605_REG_OVERDRIVE 0x0D
#define DRV2605_REG_SUSTAINP  0x0E
#define DRV2605_REG_SUSTAINN  0x0F
#define DRV2605_REG_BREAK     0x10
#define DRV2605_REG_RATEDV    0x16
#define DRV2605_REG_CLAMPV    0x17
#define DRV2605_REG_FEEDBACK  0x1A
#define DRV2605_REG_CONTROL3  0x1D

#define DRV2605_MODE_INTERNAL 0x00
#define DRV2605_MODE_STANDBY  0x40

static bool drv_ready = false;
static bool drv_sleeping = false;
static int  drv_last_pattern = -1;

static bool drv_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return (i2c_master_write_to_device(DRV2605_I2C_PORT, DRV2605_ADDR,
                                       buf, sizeof(buf), pdMS_TO_TICKS(15)) == ESP_OK);
}

void knobby_haptics_init(void)
{
    /* Probe DRV2605 on the active board's touch I2C bus (I2C_NUM_0) */
    if (!drv_write_reg(DRV2605_REG_MODE, DRV2605_MODE_INTERNAL)) {
        Serial.println("[HAPTIC] DRV2605 not detected at 0x5A");
        drv_ready = false;
        return;
    }

    drv_write_reg(DRV2605_REG_RTPIN, 0x00);
    drv_write_reg(DRV2605_REG_WAVESEQ1, 1);
    drv_write_reg(DRV2605_REG_WAVESEQ1 + 1, 0);
    drv_write_reg(DRV2605_REG_OVERDRIVE, 0);
    drv_write_reg(DRV2605_REG_SUSTAINP, 0);
    drv_write_reg(DRV2605_REG_SUSTAINN, 0);
    drv_write_reg(DRV2605_REG_BREAK, 0);

    bool is_erm = (board != NULL && board->haptic_is_erm);
    if (is_erm) {
        /* JC3636K718 uses an ERM vibration motor */
        drv_write_reg(DRV2605_REG_FEEDBACK, 0x36); /* Bit 7 = 0 (ERM) */
        drv_write_reg(DRV2605_REG_RATEDV,   0x3E);
        drv_write_reg(DRV2605_REG_CLAMPV,   0x89);
        drv_write_reg(DRV2605_REG_CONTROL3, 0x80); /* Open-loop ERM */
        drv_write_reg(DRV2605_REG_LIBRARY,  0x01); /* Library 1 = TS2200A ERM */
        Serial.println("[HAPTIC] DRV2605 ready (ERM mode - K718)");
    } else {
        /* JC3636K518 / Waveshare 1.8" knob uses an LRA motor */
        drv_write_reg(DRV2605_REG_FEEDBACK, 0xB6); /* Bit 7 = 1 (LRA) */
        drv_write_reg(DRV2605_REG_RATEDV,   0x53);
        drv_write_reg(DRV2605_REG_CLAMPV,   0x89);
        drv_write_reg(DRV2605_REG_CONTROL3, 0x20); /* Open-loop LRA friendly */
        drv_write_reg(DRV2605_REG_LIBRARY,  0x06); /* Library 6 = LRA */
        Serial.println("[HAPTIC] DRV2605 ready (LRA mode - K518)");
    }
    drv_write_reg(DRV2605_REG_MODE, DRV2605_MODE_INTERNAL); /* Internal trigger */
    drv_ready = true;
    drv_sleeping = false;
    drv_last_pattern = -1;
}

void knobby_haptics_sleep(void)
{
    if (!drv_ready || drv_sleeping) return;
    drv_write_reg(DRV2605_REG_GO, 0x00);
    drv_write_reg(DRV2605_REG_MODE, DRV2605_MODE_STANDBY);
    drv_sleeping = true;
}

static void drv_play_seq(int pattern_id, const uint8_t *seq, int count)
{
    if (!drv_ready) return;
    if (drv_sleeping) {
        drv_write_reg(DRV2605_REG_MODE, DRV2605_MODE_INTERNAL);
        drv_sleeping = false;
    }
    /* Skip rewriting WAVESEQ registers when repeating the same pattern
       (e.g., consecutive HAPTIC_TICK clicks during fast dial spins: 1 I2C write vs 3). */
    if (pattern_id != drv_last_pattern) {
        if (count > 7) count = 7;
        for (int i = 0; i < count; i++) {
            drv_write_reg((uint8_t)(DRV2605_REG_WAVESEQ1 + i), seq[i]);
        }
        drv_write_reg((uint8_t)(DRV2605_REG_WAVESEQ1 + count), 0x00);
        drv_last_pattern = pattern_id;
    }
    drv_write_reg(DRV2605_REG_GO, 0x01);
}

void knobby_haptics_play(haptic_pattern_t pattern)
{
    if (!drv_ready) return;
    switch (pattern) {
        case HAPTIC_TICK: {
            const uint8_t seq[] = { 24 };
            drv_play_seq((int)pattern, seq, 1);
            break;
        }
        case HAPTIC_TICK_FIRM: {
            const uint8_t seq[] = { 10 };
            drv_play_seq((int)pattern, seq, 1);
            break;
        }
        case HAPTIC_TURN_PASS: {
            const uint8_t seq[] = { 1 };
            drv_play_seq((int)pattern, seq, 1);
            break;
        }
        case HAPTIC_LOW_CLOCK: {
            const uint8_t seq[] = { 47 };
            drv_play_seq((int)pattern, seq, 1);
            break;
        }
        case HAPTIC_HOURGLASS_BREAK: {
            const uint8_t seq[] = { 10, 47 };
            drv_play_seq((int)pattern, seq, 2);
            break;
        }
        case HAPTIC_LETHAL_CMDR: {
            const uint8_t seq[] = { 14, 14 };
            drv_play_seq((int)pattern, seq, 2);
            break;
        }
        case HAPTIC_ELIMINATED: {
            const uint8_t seq[] = { 16 };
            drv_play_seq((int)pattern, seq, 1);
            break;
        }
        case HAPTIC_VICTORY: {
            const uint8_t seq[] = { 1, 1, 52, 14 };
            drv_play_seq((int)pattern, seq, 4);
            break;
        }
        default:
            break;
    }
}
