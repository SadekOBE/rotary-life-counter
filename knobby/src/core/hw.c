#include "hw.h"
#include "storage.h"
#include "net_sync.h"
#include "../../knobby_leds.h"
#include "../../knobby_audio.h"
#include "../../knobby_haptics.h"
#include "driver/ledc.h"
#include "esp_sleep.h"

// ---------- private constants ----------
#include "pincfg.h"
#define BACKLIGHT_PIN TFT_BLK
#define BACKLIGHT_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_TIMER LEDC_TIMER_0
#define BACKLIGHT_LEDC_CHANNEL LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_FREQ 5000
#define BACKLIGHT_LEDC_RES LEDC_TIMER_10_BIT
#define BACKLIGHT_DUTY_MAX 1023

// Tunable power/timing constants are defined in knob_hw.h

// ---------- state ----------
int brightness_percent = DEFAULT_BRIGHTNESS_PERCENT;
int volume_percent = DEFAULT_VOLUME_PERCENT;
bool dimmed = false;
float battery_voltage = 0.0f;
int battery_percent = -1;

static void check_low_battery_cutoff(void);
static uint32_t battery_sample_tick = 0;
static bool battery_sample_valid = false;
static int low_battery_consecutive = 0;
static bool battery_charging = false;
static bool battery_full_flag = false;
static bool last_unplugged_valid = false;
static int last_unplugged_pct = 50;
static float last_unplugged_voltage = 3.85f;
static bool charge_pct_known = false;
static int charge_start_pct = 50;
static uint32_t charge_start_tick = 0;
static int unplug_consecutive = 0;
static bool sleep_charge_active = false;

extern bool knob_usb_connected(void);
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
extern void knob_set_cpu_mhz(uint32_t mhz);
#endif
extern void wifi_set_enabled(bool enabled);

/* Realistic Li-Po CC/CV time-to-charge helper (minutes from 0% to pct).
   0..80% ~ 0.95%/min (~84 min), 80..100% CV taper ~ 0.45%/min (~44 min). */
static int clamp_percent(int value);

static float charge_minutes_at_pct(int pct)
{
    if (pct <= 0) return 0.0f;
    if (pct <= 80) return (float)pct / 0.95f;
    if (pct >= 100) return (80.0f / 0.95f) + (20.0f / 0.45f);
    return (80.0f / 0.95f) + ((float)(pct - 80) / 0.45f);
}

static int charge_pct_from_minutes(float mins)
{
    float t80 = 80.0f / 0.95f;
    float t100 = t80 + (20.0f / 0.45f);
    if (mins <= 0.0f) return 0;
    if (mins >= t100) return 100;
    if (mins <= t80) return clamp_percent((int)(mins * 0.95f + 0.5f));
    return clamp_percent(80 + (int)((mins - t80) * 0.45f + 0.5f));
}
static uint32_t last_activity_tick = 0;
static uint32_t undim_tick = 0;
static lv_timer_t *auto_dim_timer = NULL;
static lv_timer_t *battery_icon_timer = NULL;

#define BATTERY_ICON_MAX 8
static lv_obj_t *battery_icons[BATTERY_ICON_MAX];
static int battery_icon_count = 0;
static bool battery_icon_blink_visible = true;

/* Top-layer 10% Low Battery Warning popup + persistent badge */
static lv_obj_t *low_batt_modal = NULL;
static lv_obj_t *low_batt_modal_msg = NULL;
static lv_obj_t *low_batt_badge = NULL;
static lv_obj_t *low_batt_badge_lbl = NULL;
static int low_batt_badge_last_pct = -999;
static bool low_batt_warned_10 = false;
static bool low_batt_warned_5 = false;

// ---------- battery curve ----------
static const float battery_curve_voltages[] = {
    3.35f, 3.55f, 3.68f, 3.74f, 3.80f, 3.88f, 3.96f, 4.06f, 4.18f
};
static const int battery_curve_percentages[] = {
    0, 5, 12, 22, 34, 48, 64, 82, 100
};

// ---------- private helpers ----------
static int clamp_percent(int value)
{
    if (value < 0) return 0;
    if (value > 100) return 100;
    return value;
}

static int battery_percent_from_voltage(float voltage)
{
    size_t i;

    if (voltage <= battery_curve_voltages[0]) return 0;
    for (i = 1; i < (sizeof(battery_curve_voltages) / sizeof(battery_curve_voltages[0])); i++) {
        if (voltage <= battery_curve_voltages[i]) {
            float low_v = battery_curve_voltages[i - 1];
            float high_v = battery_curve_voltages[i];
            int low_p = battery_curve_percentages[i - 1];
            int high_p = battery_curve_percentages[i];
            float ratio = (voltage - low_v) / (high_v - low_v);
            return clamp_percent((int)(low_p + ((high_p - low_p) * ratio) + 0.5f));
        }
    }

    return 100;
}

// ---------- battery ----------
void update_battery_measurement(bool force)
{
    if (!force && battery_sample_valid && (lv_tick_elaps(battery_sample_tick) < BATTERY_SAMPLE_INTERVAL_MS)) {
        return;
    }

    battery_voltage = knob_read_battery_voltage();
    battery_sample_tick = lv_tick_get();
    battery_sample_valid = (battery_voltage > 0.0f);

    if (battery_sample_valid) {
        bool usb_now = knob_usb_connected();
        bool v_jump = (last_unplugged_valid &&
                       (battery_voltage - last_unplugged_voltage) >= 0.08f &&
                       battery_voltage >= 4.02f);
        bool v_rail = (battery_voltage >= 4.21f);

        if (usb_now || v_jump || v_rail) {
            unplug_consecutive = 0;
            if (!battery_charging) {
                battery_charging = true;
                charge_start_tick = lv_tick_get();
                if (last_unplugged_valid) {
                    charge_pct_known = true;
                    charge_start_pct = last_unplugged_pct;
                    battery_full_flag = (charge_start_pct >= 100);
                } else {
                    charge_pct_known = false;
                    charge_start_pct = 0;
                    battery_full_flag = false;
                }
            }
        } else {
            if (battery_charging) {
                if (battery_voltage < 4.14f) {
                    unplug_consecutive++;
                    if (unplug_consecutive >= 2) {
                        battery_charging = false;
                        battery_full_flag = false;
                        unplug_consecutive = 0;
                    }
                } else {
                    unplug_consecutive = 0;
                }
            }
            if (!battery_charging) {
                last_unplugged_voltage = battery_voltage;
                last_unplugged_pct = battery_percent_from_voltage(battery_voltage);
                last_unplugged_valid = true;
            }
        }
    }

    check_low_battery_cutoff();
}

bool battery_is_charging(void)
{
    return battery_charging;
}

bool battery_charge_pct_known(void)
{
    return !battery_charging || charge_pct_known;
}

int battery_get_charge_eta_min(void)
{
    if (!battery_charging || !charge_pct_known) return -1;
    float elapsed_min = (float)lv_tick_elaps(charge_start_tick) / 60000.0f;
    float total_min = charge_minutes_at_pct(100) - charge_minutes_at_pct(charge_start_pct);
    float rem = total_min - elapsed_min;
    if (rem <= 0.5f) return 0;
    return (int)(rem + 0.5f);
}

bool battery_is_full(void)
{
    if (!battery_charging) return false;
    if (charge_pct_known) {
        return (battery_get_charge_eta_min() == 0);
    }
    /* If booted already plugged in, consider full after 130 min on charger */
    return (lv_tick_elaps(charge_start_tick) >= (130UL * 60000UL));
}

void hw_set_sleep_charge_mode(bool enable)
{
    sleep_charge_active = enable;
    if (enable) {
        wifi_set_enabled(false);
        knobby_haptics_sleep();
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        knob_set_cpu_mhz(80);
#endif
        dimmed = false;
        uint32_t duty = (uint32_t)((12 * BACKLIGHT_DUTY_MAX) / 100);
        ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
        ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
        hw_reschedule_auto_dim();
    } else {
#if !defined(SIMULATOR) && !defined(__EMSCRIPTEN__)
        knob_set_cpu_mhz(CPU_FREQ_ACTIVE);
#endif
        dimmed = false;
        last_activity_tick = lv_tick_get();
        hw_reschedule_auto_dim();
        brightness_apply();
    }
}

bool hw_is_sleep_charge_mode(void)
{
    return sleep_charge_active;
}

static void check_low_battery_cutoff(void)
{
    if (!battery_sample_valid) return;

    if (battery_voltage <= LOW_BATTERY_VOLTAGE) {
        low_battery_consecutive++;
        if (low_battery_consecutive >= LOW_BATTERY_COUNT) {
            knob_enter_deep_sleep();
        }
    } else {
        low_battery_consecutive = 0;
    }
}

void knob_enter_deep_sleep(void)
{
    knobby_leds_off();
    knobby_haptics_sleep();
    /* Deep sleep with the WiFi driver live violates the IDF sleep
       contract (and this path is reachable while Table Sync is on).
       The wake is a full reboot, so the game is left for good — a
       recharged device rejoins via the in-game Invite. */
    net_sync_leave_game();

    // Turn off backlight
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, 0);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);

    // Configure 15s timer wakeup to re-check voltage
    esp_sleep_enable_timer_wakeup(LOW_BATTERY_WAKE_US);
    esp_deep_sleep_start();
}

int read_battery_percent(void)
{
    update_battery_measurement(false);
    if (!battery_sample_valid) return -1;
    if (battery_charging) {
        if (charge_pct_known) {
            float elapsed_min = (float)lv_tick_elaps(charge_start_tick) / 60000.0f;
            int est = charge_pct_from_minutes(charge_minutes_at_pct(charge_start_pct) + elapsed_min);
            if (est >= 100) battery_full_flag = true;
            return est;
        }
        return battery_is_full() ? 100 : -2; /* -2 = charging, unknown pre-plug % */
    }
    return battery_percent_from_voltage(battery_voltage);
}

// ---------- low-battery indicator ----------
void battery_icon_register(lv_obj_t *icon)
{
    if (icon == NULL || battery_icon_count >= BATTERY_ICON_MAX) return;
    battery_icons[battery_icon_count++] = icon;
    lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
}

void battery_icon_unregister(lv_obj_t *icon)
{
    int i;
    if (icon == NULL) return;
    for (i = 0; i < battery_icon_count; i++) {
        if (battery_icons[i] == icon) {
            battery_icons[i] = battery_icons[--battery_icon_count];
            return;
        }
    }
}

static void battery_icon_apply(bool visible)
{
    int i;
    for (i = 0; i < battery_icon_count; i++) {
        if (visible) lv_obj_clear_flag(battery_icons[i], LV_OBJ_FLAG_HIDDEN);
        else         lv_obj_add_flag(battery_icons[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void event_low_batt_dismiss(lv_event_t *e)
{
    (void)e;
    if (low_batt_modal != NULL) {
        lv_obj_add_flag(low_batt_modal, LV_OBJ_FLAG_HIDDEN);
    }
}

static void ensure_low_batt_warning_ui(void)
{
    lv_obj_t *top = lv_layer_top();
    if (top == NULL) return;

    if (low_batt_badge == NULL) {
        low_batt_badge = lv_obj_create(top);
        lv_obj_remove_style_all(low_batt_badge);
        lv_obj_set_size(low_batt_badge, 68, 22);
        lv_obj_set_style_radius(low_batt_badge, 11, 0);
        lv_obj_set_style_bg_color(low_batt_badge, lv_color_hex(0xD50000), 0);
        lv_obj_set_style_bg_opa(low_batt_badge, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(low_batt_badge, 1, 0);
        lv_obj_set_style_border_color(low_batt_badge, lv_color_white(), 0);
        lv_obj_align(low_batt_badge, LV_ALIGN_TOP_MID, 0, 8);
        lv_obj_clear_flag(low_batt_badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(low_batt_badge, LV_OBJ_FLAG_HIDDEN);

        low_batt_badge_lbl = lv_label_create(low_batt_badge);
        lv_label_set_text(low_batt_badge_lbl, LV_SYMBOL_BATTERY_EMPTY " 10%");
        lv_obj_set_style_text_color(low_batt_badge_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(low_batt_badge_lbl, &lv_font_montserrat_12, 0);
        lv_obj_center(low_batt_badge_lbl);
    }

    if (low_batt_modal == NULL) {
        low_batt_modal = lv_obj_create(top);
        lv_obj_remove_style_all(low_batt_modal);
        lv_obj_set_size(low_batt_modal, 232, 152);
        lv_obj_set_style_radius(low_batt_modal, 20, 0);
        lv_obj_set_style_bg_color(low_batt_modal, lv_color_hex(0x1C1C1E), 0);
        lv_obj_set_style_bg_opa(low_batt_modal, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(low_batt_modal, 2, 0);
        lv_obj_set_style_border_color(low_batt_modal, lv_color_hex(0xFF453A), 0);
        lv_obj_align(low_batt_modal, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(low_batt_modal, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(low_batt_modal, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *title = lv_label_create(low_batt_modal);
        lv_label_set_text(title, LV_SYMBOL_WARNING " Low Battery");
        lv_obj_set_style_text_color(title, lv_color_hex(0xFF453A), 0);
        lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);

        low_batt_modal_msg = lv_label_create(low_batt_modal);
        lv_label_set_text(low_batt_modal_msg, "10% remaining\nPlease charge soon");
        lv_obj_set_style_text_color(low_batt_modal_msg, lv_color_white(), 0);
        lv_obj_set_style_text_font(low_batt_modal_msg, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(low_batt_modal_msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(low_batt_modal_msg, LV_ALIGN_CENTER, 0, -4);

        lv_obj_t *ok_btn = lv_btn_create(low_batt_modal);
        lv_obj_remove_style_all(ok_btn);
        lv_obj_set_size(ok_btn, 108, 34);
        lv_obj_set_style_radius(ok_btn, 17, 0);
        lv_obj_set_style_bg_color(ok_btn, lv_color_hex(0xFF453A), 0);
        lv_obj_set_style_bg_opa(ok_btn, LV_OPA_COVER, 0);
        lv_obj_align(ok_btn, LV_ALIGN_BOTTOM_MID, 0, -14);
        lv_obj_add_event_cb(ok_btn, event_low_batt_dismiss, LV_EVENT_CLICKED, NULL);

        lv_obj_t *ok_lbl = lv_label_create(ok_btn);
        lv_label_set_text(ok_lbl, "OK");
        lv_obj_set_style_text_color(ok_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(ok_lbl, &lv_font_montserrat_14, 0);
        lv_obj_center(ok_lbl);
    }
}

static void battery_icon_timer_cb(lv_timer_t *timer)
{
    char buf[48];
    int pct = read_battery_percent();

    if (pct < 0 || pct > LOW_BATTERY_INDICATOR_PCT) {
        battery_icon_blink_visible = true;
        battery_icon_apply(false);
        low_batt_badge_last_pct = -999;
        if (pct > LOW_BATTERY_INDICATOR_PCT + 2) {
            low_batt_warned_10 = false;
            low_batt_warned_5 = false;
        }
        if (low_batt_badge != NULL && !lv_obj_has_flag(low_batt_badge, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(low_batt_badge, LV_OBJ_FLAG_HIDDEN);
        }
        if (low_batt_modal != NULL && !lv_obj_has_flag(low_batt_modal, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(low_batt_modal, LV_OBJ_FLAG_HIDDEN);
        }
        if (timer != NULL) {
            lv_timer_set_period(timer, BATTERY_SAMPLE_INTERVAL_MS);
        }
        return;
    }

    ensure_low_batt_warning_ui();

    if (low_batt_badge != NULL && low_batt_badge_lbl != NULL) {
        if (low_batt_badge_last_pct != pct) {
            low_batt_badge_last_pct = pct;
            snprintf(buf, sizeof(buf), LV_SYMBOL_BATTERY_EMPTY " %d%%", pct);
            lv_label_set_text(low_batt_badge_lbl, buf);
        }
        if (lv_obj_has_flag(low_batt_badge, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_clear_flag(low_batt_badge, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(low_batt_badge);
        }
    }

    /* Fire warning modal once when reaching <= 10%, and again at <= 5% critical */
    if (!low_batt_warned_10 || (pct <= LOW_BATTERY_BLINK_PCT && !low_batt_warned_5)) {
        low_batt_warned_10 = true;
        if (pct <= LOW_BATTERY_BLINK_PCT) low_batt_warned_5 = true;
        if (low_batt_modal != NULL && low_batt_modal_msg != NULL) {
            snprintf(buf, sizeof(buf), "%d%% battery remaining\nPlease charge soon", pct);
            lv_label_set_text(low_batt_modal_msg, buf);
            lv_obj_clear_flag(low_batt_modal, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(low_batt_modal);
        }
    }

    if (pct > LOW_BATTERY_BLINK_PCT) {
        battery_icon_blink_visible = true;
        battery_icon_apply(true);
        if (timer != NULL) {
            lv_timer_set_period(timer, BATTERY_SAMPLE_INTERVAL_MS);
        }
        return;
    }
    if (timer != NULL) {
        lv_timer_set_period(timer, BATTERY_BLINK_PERIOD_MS);
    }
    battery_icon_apply(battery_icon_blink_visible);
    battery_icon_blink_visible = !battery_icon_blink_visible;
}

// ---------- brightness ----------
static void brightness_init(void)
{
    ledc_timer_config_t ledc_timer = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .duty_resolution = BACKLIGHT_LEDC_RES,
        .timer_num = BACKLIGHT_LEDC_TIMER,
        .freq_hz = BACKLIGHT_LEDC_FREQ,
        .clk_cfg = LEDC_USE_RTC8M_CLK
    };
    ledc_timer_config(&ledc_timer);

    ledc_channel_config_t ledc_channel = {
        .gpio_num = BACKLIGHT_PIN,
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .channel = BACKLIGHT_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BACKLIGHT_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0
    };
    ledc_channel_config(&ledc_channel);
}

void brightness_apply(void)
{
    uint32_t duty = (uint32_t)((brightness_percent * BACKLIGHT_DUTY_MAX) / 100);
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
}

void change_brightness(int delta)
{
    brightness_percent = clamp_brightness(brightness_percent + delta);
    nvs_set_brightness(brightness_percent);
    brightness_apply();
}

void volume_apply(void)
{
    knobby_audio_set_volume(volume_percent);
}

void change_volume(int delta)
{
    volume_percent = clamp_volume(volume_percent + delta);
    nvs_set_volume(volume_percent);
    volume_apply();
}

// ---------- auto-dim ----------
void hw_reschedule_auto_dim(void)
{
    if (auto_dim_timer == NULL) return;
    int dim_setting = nvs_get_auto_dim();
    if (sleep_charge_active || dimmed || dim_setting == AUTO_DIM_OFF) {
        lv_timer_pause(auto_dim_timer);
        return;
    }
    uint32_t timeout = auto_dim_ms[dim_setting];
    uint32_t elapsed = lv_tick_elaps(last_activity_tick);
    uint32_t rem = (elapsed >= timeout) ? 50U : (timeout - elapsed);
    if (rem < 50U) rem = 50U;
    lv_timer_set_period(auto_dim_timer, rem);
    lv_timer_reset(auto_dim_timer);
    lv_timer_resume(auto_dim_timer);
}

bool activity_kick(void)
{
    bool was_dimmed = dimmed;
    last_activity_tick = lv_tick_get();
    if (dimmed) {
        dimmed = false;
        undim_tick = last_activity_tick;
        brightness_apply();
        hw_reschedule_auto_dim();
    }
    return was_dimmed;
}

uint32_t hw_get_last_activity_tick(void)
{
    return last_activity_tick;
}

bool in_undim_grace(void)
{
    return undim_tick != 0 && lv_tick_elaps(undim_tick) < UNDIM_GRACE_MS;
}

static void auto_dim_timer_cb(lv_timer_t *timer)
{
    int dim_setting = nvs_get_auto_dim();
    if (sleep_charge_active || dim_setting == AUTO_DIM_OFF || dimmed) {
        if (timer != NULL) lv_timer_pause(timer);
        return;
    }

    uint32_t timeout = auto_dim_ms[dim_setting];
    uint32_t elapsed = lv_tick_elaps(last_activity_tick);
    if (elapsed >= timeout) {
        dimmed = true;
        knobby_leds_off();
        knobby_haptics_sleep();
        uint32_t duty = (uint32_t)((AUTO_DIM_BRIGHTNESS * BACKLIGHT_DUTY_MAX) / 100);
        ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
        ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
        if (timer != NULL) {
            lv_timer_pause(timer);
        }
        return;
    }

    /* User was active since last schedule; sleep until exact remaining deadline. */
    if (timer != NULL) {
        uint32_t rem = timeout - elapsed;
        if (rem < 50U) rem = 50U;
        lv_timer_set_period(timer, rem);
        lv_timer_reset(timer);
    }
}

// ---------- init ----------
void knob_hw_init(void)
{
    knob_nvs_init();
    brightness_init();
    brightness_percent = nvs_get_brightness();
    volume_percent = nvs_get_volume();
    volume_apply();
    last_activity_tick = lv_tick_get();
    auto_dim_timer = lv_timer_create(auto_dim_timer_cb, AUTO_DIM_CHECK_PERIOD_MS, NULL);
    hw_reschedule_auto_dim();
    battery_icon_timer = lv_timer_create(battery_icon_timer_cb, BATTERY_SAMPLE_INTERVAL_MS, NULL);
    if (battery_icon_timer != NULL) {
        lv_timer_ready(battery_icon_timer);
    }
}
