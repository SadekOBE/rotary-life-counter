#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_bt.h"
#include "esp_sleep.h"
#include "driver/gpio.h"
#include "soc/usb_serial_jtag_struct.h"

#include "board_detect.h"
#include "scr_st77916.h"
#include <lvgl.h>
#include "hal/lv_hal.h"
#include "knob.h"
#include "src/core/hw.h"
#include "knobby_net.h"
#include "knobby_scryfall.h"
#include "knobby_haptics.h"
#include "knobby_leds.h"
#include "knobby_audio.h"
#include "knobby_ota.h"
#include "knobby_web_bridge.h"
extern "C" {
#include "src/mods/mtg/profiles.h"
}

static const float BATTERY_DIVIDER_RATIO = 2.0f;
static const float BATTERY_CALIBRATION_SCALE = 1.0f;
static const float BATTERY_CALIBRATION_OFFSET = 0.0f;
static float battery_voltage_filtered = 0.0f;
static bool battery_voltage_has_value = false;

extern "C" float knob_read_battery_voltage(void)
{
  uint32_t millivolts = 0;
  uint32_t sum = 0;
  uint32_t min_sample = UINT32_MAX;
  uint32_t max_sample = 0;
  const int sample_count = 16;
  float measured_voltage = 0.0f;

  analogSetPinAttenuation(BATTERY_ADC_PIN_NUM, ADC_11db);
  for (int i = 0; i < sample_count; i++) {
    uint32_t sample = analogReadMilliVolts(BATTERY_ADC_PIN_NUM);
    sum += sample;
    if (sample < min_sample) min_sample = sample;
    if (sample > max_sample) max_sample = sample;
    delayMicroseconds(250);
  }

  sum -= min_sample;
  sum -= max_sample;
  millivolts = sum / (sample_count - 2);
  if (millivolts == 0) {
    return 0.0f;
  }

  measured_voltage = (((float)millivolts * BATTERY_DIVIDER_RATIO) / 1000.0f);
  measured_voltage = (measured_voltage * BATTERY_CALIBRATION_SCALE) + BATTERY_CALIBRATION_OFFSET;

  if (!battery_voltage_has_value) {
    battery_voltage_filtered = measured_voltage;
    battery_voltage_has_value = true;
  } else {
    battery_voltage_filtered = (battery_voltage_filtered * 0.7f) + (measured_voltage * 0.3f);
  }

  return battery_voltage_filtered;
}

void setup()
{
  // Detect which board we're running on before any pin-dependent init
  board_detect();

  // Early low-battery check: take 3 readings 50ms apart to confirm
  // genuinely low voltage before sleeping.  Catches deep-sleep timer
  // wakes and power-cycles after a safety shutdown, while a single
  // noisy ADC reading on a healthy battery won't prevent boot.
  {
    int low_count = 0;
    for (int i = 0; i < LOW_BATTERY_COUNT; i++) {
      float v = knob_read_battery_voltage();
      if (v > 0.0f && v <= LOW_BATTERY_VOLTAGE) {
        low_count++;
      }
      if (i < LOW_BATTERY_COUNT - 1) delay(50);
    }
    if (low_count >= LOW_BATTERY_COUNT) {
      knob_enter_deep_sleep();
    }
  }

  // Force backlight off immediately — the pin floats high between power-on
  // and LEDC init, briefly showing garbled LCD contents.
  pinMode(TFT_BLK, OUTPUT);
  digitalWrite(TFT_BLK, LOW);

  // Use the configured active CPU frequency for easier tuning.
  setCpuFrequencyMhz(CPU_FREQ_ACTIVE);

  // Disable Bluetooth permanently to save power (Wi-Fi starts OFF until needed)
  esp_bt_controller_disable();
  esp_bt_controller_deinit();
#ifdef CONFIG_BT_ENABLED
  esp_bt_controller_mem_release(ESP_BT_MODE_BTDM);
#endif

  delay(200);
  Serial.begin(115200);

  /* Initialize LwIP / esp_netif & SPIFFS while internal SRAM is ~250KB free */
  esp_netif_init();
  esp_event_loop_create_default();
  knobby_scryfall_init();
  Serial.printf("[BOOT] Free internal SRAM: %u bytes, PSRAM: %u bytes\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

  scr_lvgl_init();
  knobby_haptics_init();
  knobby_leds_init();
  knobby_audio_init();
  knob_gui();

  // Table Sync sessions are RAM-only: every boot starts with the radio
  // fully deinitialized until the user starts or joins a game.

  // Keep RTC8M clock alive during light sleep so LEDC PWM (backlight) continues
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC8M, ESP_PD_OPTION_ON);
  gpio_sleep_sel_dis((gpio_num_t)TFT_BLK);

  // Configure light sleep GPIO wakeup capability (individual pins are armed
  // around esp_light_sleep_start() with CPU interrupts temporarily disabled
  // so level-triggered wakeups can never trigger a CPU ISR storm).
  esp_sleep_enable_gpio_wakeup();
  // Timer wakeup duration is set dynamically in loop() from lv_timer_handler()'s
  // next-deadline value so the CPU only wakes when LVGL actually needs to run.
}

// Minimum idle interval before using light sleep.
// Below this threshold we fall back to vTaskDelay to avoid sleep/wake overhead.
#define ACTIVE_SLEEP_MIN_MS 10U

// Longest idle delay while Table Sync is on, so queued remote packets are
// applied promptly even when LVGL has no timer due for a while.
#define NET_SYNC_IDLE_MAX_MS 45U
#define CPU_BOOST_HOLD_MS    2500UL

// Detect active USB host by checking if the SOF frame counter is advancing.
// USB hosts send Start-of-Frame every 1ms; a changing counter means plugged in.
static bool usb_host_active(void)
{
  static uint32_t prev_sof = 0;
  static uint32_t last_sof_change_ms = 0;
  uint32_t sof = USB_SERIAL_JTAG.fram_num.sof_frame_index;
  if (sof != prev_sof) {
    prev_sof = sof;
    last_sof_change_ms = millis();
  }
  return (last_sof_change_ms != 0 && (millis() - last_sof_change_ms) < 500UL);
}

extern "C" bool knob_usb_connected(void)
{
  return usb_host_active();
}

static uint32_t current_cpu_mhz = CPU_FREQ_ACTIVE;

extern "C" void knob_set_cpu_mhz(uint32_t mhz)
{
  if (mhz == current_cpu_mhz) return;
  setCpuFrequencyMhz(mhz);
  current_cpu_mhz = mhz;
}

void loop()
{
  static uint32_t light_sleep_hold_until_ms = 0;
  uint32_t time_till_next;

  scr_touch_poll_wake();
  knob_process_pending();
  knobby_net_process();
  knobby_web_bridge_process();
  knobby_scryfall_process();
  knobby_ota_process();
  time_till_next = lv_timer_handler();

  bool sleep_hold_active = ((int32_t)(millis() - light_sleep_hold_until_ms) < 0);

  // Universal dynamic 80/240 MHz CPU scaling whenever awake:
  // Stay at 240 MHz during input, animations, Scryfall/OTA/Phone Bridge, or audio;
  // drop smoothly to 80 MHz while idle on the table (APB stays 80 MHz).
  if (!hw_is_sleep_charge_mode()) {
    bool need_boost = sleep_hold_active ||
                      (lv_tick_elaps(hw_get_last_activity_tick()) < CPU_BOOST_HOLD_MS) ||
                      knobby_scryfall_busy() ||
                      knobby_ota_is_active() ||
                      knobby_web_bridge_is_active() ||
                      knobby_audio_is_active() ||
                      (lv_anim_count_running() > 0);
    knob_set_cpu_mhz(need_boost ? CPU_FREQ_ACTIVE : 80U);
  }

  // Light sleep powers down the modem and would drop ESP-NOW packets, so
  // Table Sync keeps the CPU on capped vTaskDelay idles instead.
  // Cap timer wakeup to 60s so LV_NO_TIMER_READY (0xFFFFFFFF) never overflows.
  uint32_t sleep_ms = (time_till_next > 60000U) ? 60000U : time_till_next;

  if (sleep_ms >= ACTIVE_SLEEP_MIN_MS && !sleep_hold_active && !usb_host_active() &&
      !iot_knob_is_active() && !scr_touch_is_active() &&
      !knobby_net_active() && !knobby_scryfall_busy() && !wifi_is_enabled() &&
      !knobby_ota_is_active() && !knobby_web_bridge_is_active() && !knobby_audio_is_active()) {
    /* Disable CPU GPIO interrupts BEFORE switching pins to level-triggered
       light-sleep wakeup so a held encoder/touch pin level on wake can never
       cause an infinite level-triggered ISR storm (IWDT crash). */
    iot_knob_prepare_sleep();
    if (TOUCH_PIN_NUM_INT >= 0) {
      gpio_intr_disable((gpio_num_t)TOUCH_PIN_NUM_INT);
      gpio_wakeup_enable((gpio_num_t)TOUCH_PIN_NUM_INT, GPIO_INTR_LOW_LEVEL);
    }
    uint8_t level_a = gpio_get_level((gpio_num_t)ROTARY_ENC_PIN_A);
    uint8_t level_b = gpio_get_level((gpio_num_t)ROTARY_ENC_PIN_B);
    gpio_wakeup_enable((gpio_num_t)ROTARY_ENC_PIN_A, level_a ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL);
    gpio_wakeup_enable((gpio_num_t)ROTARY_ENC_PIN_B, level_b ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL);
    esp_sleep_enable_timer_wakeup((uint64_t)sleep_ms * 1000ULL);
    esp_light_sleep_start();
    gpio_wakeup_disable((gpio_num_t)ROTARY_ENC_PIN_A);
    gpio_wakeup_disable((gpio_num_t)ROTARY_ENC_PIN_B);
    if (TOUCH_PIN_NUM_INT >= 0) {
      gpio_wakeup_disable((gpio_num_t)TOUCH_PIN_NUM_INT);
      gpio_set_intr_type((gpio_num_t)TOUCH_PIN_NUM_INT, GPIO_INTR_NEGEDGE);
      gpio_intr_enable((gpio_num_t)TOUCH_PIN_NUM_INT);
    }
    /* Restore ANYEDGE interrupts on encoder pins after light sleep level-wakeup */
    iot_knob_wake();
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) {
      /* Keep CPU awake briefly after a touch/encoder GPIO wake so the 4ms
         rotary debounce task and I2C touch read finish capturing the very
         first detent or tap cleanly without re-entering light sleep. */
      light_sleep_hold_until_ms = millis() + 80UL;
      /* Always wake touch poll once on GPIO wake so a brief ~100us CST816S
         active-low INT pulse is never missed even if INT already went high. */
      touch_irq_pending = true;
      scr_touch_poll_wake();
    }
  } else {
    /* CRITICAL: Unlike esp_light_sleep_start(), vTaskDelay() CANNOT be woken
       by GPIO interrupts. Since idle LVGL timers are paused/scaled up to 60s,
       we MUST ALWAYS cap delay_ms short here so knob turns and taps are
       processed immediately with zero freezing. */
    uint32_t delay_ms = time_till_next;
    if (sleep_hold_active || iot_knob_is_active() || scr_touch_is_active()) {
      if (delay_ms > 4U) delay_ms = 4U;
    } else if (knobby_web_bridge_is_active() || knobby_audio_is_active() || usb_host_active()) {
      if (delay_ms > 12U) delay_ms = 12U;
    } else {
      if (delay_ms > NET_SYNC_IDLE_MAX_MS) delay_ms = NET_SYNC_IDLE_MAX_MS;
    }
    if (delay_ms < 1U) delay_ms = 1U;
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
  }
}
