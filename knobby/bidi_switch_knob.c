/*
 * SPDX-FileCopyrightText: 2016-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *
 *
 * Modified by planevina 2025-01-20
 */

#ifndef SIMULATOR  /* whole file is ESP32 hardware — excluded from sim/web builds */

#include <stdio.h>
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bidi_switch_knob.h"

static const char *TAG = "Knob";

// ---------- tunable polling constants ----------
// Event-driven 4 ms debounce: stays completely asleep (0 wakes/sec) until
// either encoder pin changes edge, then polls at 4 ms for 80 ms of quiet.
#define TICKS_INTERVAL      4     /* ms between encoder GPIO samples while turning */
#define DEBOUNCE_TICKS      2     /* consecutive same-level samples needed to confirm edge */
#define KNOB_IDLE_STOP_TICKS 20   /* 20 * 4 ms = 80 ms quiet before sleeping */

#define KNOB_CHECK(a, str, ret_val)                               \
    if (!(a))                                                     \
    {                                                             \
        ESP_LOGE(TAG, "%s(%d): %s", __FUNCTION__, __LINE__, str); \
        return (ret_val);                                         \
    }

#define KNOB_CHECK_GOTO(a, str, label)                                         \
    if (!(a))                                                                  \
    {                                                                          \
        ESP_LOGE(TAG, "%s:%d (%s):%s", __FILE__, __LINE__, __FUNCTION__, str); \
        goto label;                                                            \
    }

#define CALL_EVENT_CB(ev) \
    if (knob->cb[ev])     \
    knob->cb[ev](knob, knob->usr_data[ev])

typedef struct Knob
{
    bool encoder_a_change;                          /*<! true means Encoder A phase Inverted*/
    bool encoder_b_change;                          /*<! true means Encoder B phase Inverted*/
    uint8_t debounce_a_cnt;                         /*!< Encoder A phase debounce count */
    uint8_t debounce_b_cnt;                         /*!< Encoder B phase debounce count */
    uint8_t encoder_a_level;                        /*!< Encoder A phase current level */
    uint8_t encoder_b_level;                        /*!< Encoder B phase current Level */
    knob_event_t event;                             /*!< Current event */
    int count_value;                                /*!< Knob count */
    uint8_t (*hal_knob_level)(void *hardware_data); /*!< Get current level */
    void *encoder_a;                                /*!< Encoder A phase gpio number */
    void *encoder_b;                                /*!< Encoder B phase gpio number */
    void *usr_data[KNOB_EVENT_MAX];                 /*!< User data for event */
    knob_cb_t cb[KNOB_EVENT_MAX];                   /*!< Event callback */
    struct Knob *next;                              /*!< Next pointer */
} knob_dev_t;

static knob_dev_t *s_head_handle = NULL;
static TaskHandle_t s_knob_task_handle = NULL;
static volatile bool s_knob_enabled = true;
static volatile bool s_knob_edge_flag = false;
static volatile bool s_knob_polling_active = false;

static void IRAM_ATTR knob_gpio_isr(void *arg)
{
    (void)arg;
    s_knob_edge_flag = true;
    if (s_knob_task_handle != NULL && s_knob_enabled) {
        BaseType_t hp_woken = pdFALSE;
        vTaskNotifyGiveFromISR(s_knob_task_handle, &hp_woken);
        if (hp_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

// Returns true if either encoder channel changed or is mid-debounce (low)
static bool process_knob_channel(uint8_t current_level, uint8_t *prev_level,
                                 uint8_t *debounce_cnt, int *count_value,
                                 knob_event_t event, bool is_increment, knob_dev_t *knob)
{
    bool active = (current_level == 0) || (current_level != *prev_level);
    if (current_level == 0)
    {
        if (current_level != *prev_level)
            *debounce_cnt = 0;
        else
            (*debounce_cnt)++;
    }
    else
    {
        if (current_level != *prev_level && ++(*debounce_cnt) >= DEBOUNCE_TICKS)
        {
            *debounce_cnt = 0;
            *count_value += is_increment ? 1 : -1;
            knob->event = event;
            CALL_EVENT_CB(event);
        }
        else
            *debounce_cnt = 0;
    }
    *prev_level = current_level;
    return active;
}

static bool knob_handler(knob_dev_t *knob)
{
    uint8_t pha_value = knob->hal_knob_level(knob->encoder_a);
    uint8_t phb_value = knob->hal_knob_level(knob->encoder_b);

    bool act_a = process_knob_channel(pha_value, &knob->encoder_a_level,
                                      &knob->debounce_a_cnt, &knob->count_value,
                                      KNOB_RIGHT, true, knob);

    bool act_b = process_knob_channel(phb_value, &knob->encoder_b_level,
                                      &knob->debounce_b_cnt, &knob->count_value,
                                      KNOB_LEFT, false, knob);
    return act_a || act_b;
}

static void knob_event_task(void *arg)
{
    (void)arg;
    const TickType_t sample_ticks = (pdMS_TO_TICKS(TICKS_INTERVAL) > 0) ? pdMS_TO_TICKS(TICKS_INTERVAL) : 1;
    for (;;)
    {
        /* Sleep completely (0 wakes/sec) until a GPIO edge or light-sleep wake arrives */
        s_knob_polling_active = false;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!s_knob_enabled) continue;

        s_knob_polling_active = true;
        int quiet_ticks = 0;
        while (s_knob_enabled && quiet_ticks < KNOB_IDLE_STOP_TICKS)
        {
            s_knob_edge_flag = false;
            bool any_active = false;
            for (knob_dev_t *target = s_head_handle; target; target = target->next)
            {
                if (knob_handler(target)) {
                    any_active = true;
                }
            }
            if (any_active || s_knob_edge_flag) {
                quiet_ticks = 0;
            } else {
                quiet_ticks++;
            }
            vTaskDelay(sample_ticks);
        }
        s_knob_polling_active = false;
    }
}

static void knob_attach_edge_isr(uint32_t gpio_num)
{
    esp_err_t isr_ret = gpio_install_isr_service(0);
    (void)isr_ret; /* ESP_ERR_INVALID_STATE is expected when already installed */
    gpio_set_intr_type((gpio_num_t)gpio_num, GPIO_INTR_ANYEDGE);
    gpio_isr_handler_remove((gpio_num_t)gpio_num);
    gpio_isr_handler_add((gpio_num_t)gpio_num, knob_gpio_isr, NULL);
    gpio_intr_enable((gpio_num_t)gpio_num);
}

knob_handle_t iot_knob_create(const knob_config_t *config)
{
    KNOB_CHECK(NULL != config, "config pointer can't be NULL!", NULL)
    KNOB_CHECK(config->gpio_encoder_a != config->gpio_encoder_b, "encoder A can't be the same as encoder B", NULL);

    knob_dev_t *knob = (knob_dev_t *)calloc(1, sizeof(knob_dev_t));
    KNOB_CHECK(NULL != knob, "alloc knob failed", NULL);

    esp_err_t ret = ESP_OK;
    ret = knob_gpio_init(config->gpio_encoder_a);
    KNOB_CHECK(ESP_OK == ret, "encoder A gpio init failed", NULL);
    ret = knob_gpio_init(config->gpio_encoder_b);
    KNOB_CHECK_GOTO(ESP_OK == ret, "encoder B gpio init failed", _encoder_deinit);

    knob->hal_knob_level = knob_gpio_get_key_level;
    knob->encoder_a = (void *)(long)config->gpio_encoder_a;
    knob->encoder_b = (void *)(long)config->gpio_encoder_b;

    knob->encoder_a_level = knob->hal_knob_level(knob->encoder_a);
    knob->encoder_b_level = knob->hal_knob_level(knob->encoder_b);

    knob->event = KNOB_NONE;

    knob->next = s_head_handle;
    s_head_handle = knob;

    if (s_knob_task_handle == NULL)
    {
        xTaskCreatePinnedToCore(knob_event_task, "knob_evt", 3072, NULL, 5, &s_knob_task_handle, 0);
    }

    s_knob_enabled = true;
    knob_attach_edge_isr(config->gpio_encoder_a);
    knob_attach_edge_isr(config->gpio_encoder_b);

    ESP_LOGI(TAG, "Iot Knob Config Succeed (event-driven), encoder A:%d, encoder B:%d",
             config->gpio_encoder_a, config->gpio_encoder_b);
    return (knob_handle_t)knob;

_encoder_deinit:
    knob_gpio_deinit(config->gpio_encoder_b);
    knob_gpio_deinit(config->gpio_encoder_a);
    return NULL;
}

esp_err_t iot_knob_register_cb(knob_handle_t knob_handle, knob_event_t event, knob_cb_t cb, void *usr_data)
{
    KNOB_CHECK(NULL != knob_handle, "Pointer of handle is invalid", ESP_ERR_INVALID_ARG);
    KNOB_CHECK(event < KNOB_EVENT_MAX, "event is invalid", ESP_ERR_INVALID_ARG);
    knob_dev_t *knob = (knob_dev_t *)knob_handle;
    knob->cb[event] = cb;
    knob->usr_data[event] = usr_data;
    return ESP_OK;
}

esp_err_t iot_knob_unregister_cb(knob_handle_t knob_handle, knob_event_t event)
{
    KNOB_CHECK(NULL != knob_handle, "Pointer of handle is invalid", ESP_ERR_INVALID_ARG);
    KNOB_CHECK(event < KNOB_EVENT_MAX, "event is invalid", ESP_ERR_INVALID_ARG);
    knob_dev_t *knob = (knob_dev_t *)knob_handle;
    knob->cb[event] = NULL;
    knob->usr_data[event] = NULL;
    return ESP_OK;
}

knob_event_t iot_knob_get_event(knob_handle_t knob_handle)
{
    KNOB_CHECK(NULL != knob_handle, "Pointer of handle is invalid", ESP_ERR_INVALID_ARG);
    knob_dev_t *knob = (knob_dev_t *)knob_handle;
    return knob->event;
}

int iot_knob_get_count_value(knob_handle_t knob_handle)
{
    KNOB_CHECK(NULL != knob_handle, "Pointer of handle is invalid", ESP_ERR_INVALID_ARG);
    knob_dev_t *knob = (knob_dev_t *)knob_handle;
    return knob->count_value;
}

esp_err_t iot_knob_clear_count_value(knob_handle_t knob_handle)
{
    KNOB_CHECK(NULL != knob_handle, "Pointer of handle is invalid", ESP_ERR_INVALID_ARG);
    knob_dev_t *knob = (knob_dev_t *)knob_handle;
    knob->count_value = 0;
    return ESP_OK;
}

esp_err_t iot_knob_resume(void)
{
    s_knob_enabled = true;
    iot_knob_wake();
    return ESP_OK;
}

esp_err_t iot_knob_stop(void)
{
    s_knob_enabled = false;
    return ESP_OK;
}

bool iot_knob_is_active(void)
{
    return s_knob_polling_active || s_knob_edge_flag;
}

void iot_knob_prepare_sleep(void)
{
    /* Disable CPU GPIO interrupts BEFORE gpio_wakeup_enable() switches int_type
       to level-triggered (LOW_LEVEL/HIGH_LEVEL); otherwise waking on a held
       encoder level fires knob_gpio_isr() infinitely -> IWDT crash. */
    for (knob_dev_t *target = s_head_handle; target; target = target->next)
    {
        gpio_intr_disable((gpio_num_t)(long)target->encoder_a);
        gpio_intr_disable((gpio_num_t)(long)target->encoder_b);
    }
}

void iot_knob_wake(void)
{
    /* Restore ANYEDGE interrupts FIRST, then re-enable CPU GPIO interrupts.
       Only wake the debounce task if an encoder pin actually moved during sleep. */
    bool pin_moved = false;
    for (knob_dev_t *target = s_head_handle; target; target = target->next)
    {
        gpio_num_t pin_a = (gpio_num_t)(long)target->encoder_a;
        gpio_num_t pin_b = (gpio_num_t)(long)target->encoder_b;
        gpio_set_intr_type(pin_a, GPIO_INTR_ANYEDGE);
        gpio_set_intr_type(pin_b, GPIO_INTR_ANYEDGE);
        gpio_intr_enable(pin_a);
        gpio_intr_enable(pin_b);
        if (target->hal_knob_level(target->encoder_a) != target->encoder_a_level ||
            target->hal_knob_level(target->encoder_b) != target->encoder_b_level)
        {
            pin_moved = true;
        }
    }
    if ((pin_moved || s_knob_edge_flag) && s_knob_task_handle != NULL && s_knob_enabled)
    {
        xTaskNotifyGive(s_knob_task_handle);
    }
}

esp_err_t knob_gpio_init(uint32_t gpio_num)
{
    gpio_config_t gpio_cfg = {
        .pin_bit_mask = (1ULL << gpio_num),
        .mode = GPIO_MODE_INPUT,
        .intr_type = GPIO_INTR_DISABLE,
        .pull_up_en = 1,
    };
    esp_err_t ret = gpio_config(&gpio_cfg);

    return ret;
}

esp_err_t knob_gpio_deinit(uint32_t gpio_num)
{
    return gpio_reset_pin(gpio_num);
}

uint8_t knob_gpio_get_key_level(void *gpio_num)
{
    return (uint8_t)gpio_get_level((uint32_t)gpio_num);
}

#endif /* SIMULATOR */
