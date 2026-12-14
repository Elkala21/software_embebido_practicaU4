#include "system_tasks.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "bsp_adc.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_rgb_led.h"
#include "bsp_servo.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define SYSTEM_ON_BIT           (1U << 0)

#define TASK_STACK_BYTES        4096
#define BUTTON_TASK_PRIORITY    5
#define SERVO_TASK_PRIORITY     4
#define ALARM_TASK_PRIORITY     4
#define LDR_TASK_PRIORITY       3
#define OLED_TASK_PRIORITY      1

#define LDR_PERIOD_MS           50
#define LDR_RAW_DARK            400
#define LDR_RAW_BRIGHT          3500

#define ALARM_TOLERANCE_DEG     5
#define ALARM_CENTER_DEG        (BSP_SERVO_ANGLE_MAX_DEG / 2)
#define ALARM_TIMEOUT_MS        200

#define OLED_PERIOD_MS          200
#define OLED_TEXT_SIZE          (BSP_DISPLAY_LINE_CHARS + 1)

#define QUEUE_LENGTH            5

typedef struct {
    uint16_t    light_raw;
    uint8_t     angle_deg;
    const char  *led_text;
} system_status_t;

static const char *TAG = "system";

static const char *const off_lines[BSP_DISPLAY_LINE_COUNT] = {"SISTEMA OFF"};

static EventGroupHandle_t system_events = NULL;
static QueueHandle_t light_queue = NULL;
static QueueHandle_t angle_queue = NULL;
static SemaphoreHandle_t status_mutex = NULL;

static system_status_t status = {.led_text = "apagado"};

static uint8_t light_to_angle(uint16_t raw)
{
    if (raw <= LDR_RAW_DARK) {
        return 0;
    }

    if (raw >= LDR_RAW_BRIGHT) {
        return BSP_SERVO_ANGLE_MAX_DEG;
    }

    return (uint8_t)(((uint32_t)(raw - LDR_RAW_DARK) * BSP_SERVO_ANGLE_MAX_DEG) / (LDR_RAW_BRIGHT - LDR_RAW_DARK));
}

static void set_alarm(uint8_t red, uint8_t green, const char *led_text)
{
    ESP_ERROR_CHECK(bsp_rgb_led_set_channel(BSP_RGB_LED_CHANNEL_RED, red));
    ESP_ERROR_CHECK(bsp_rgb_led_set_channel(BSP_RGB_LED_CHANNEL_GREEN, green));

    (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
    status.led_text = led_text;
    (void)xSemaphoreGive(status_mutex);
}

static void show_lines(const char *const lines[BSP_DISPLAY_LINE_COUNT])
{
    esp_err_t err = bsp_display_write_lines(lines);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display not responding: %s", esp_err_to_name(err));
    }
}

static void button_task(void *arg)
{
    (void)arg;

    while (true) {
        ESP_ERROR_CHECK(bsp_button_wait_press());

        EventBits_t bits = xEventGroupGetBits(system_events);

        if ((bits & SYSTEM_ON_BIT) != 0) {
            xEventGroupClearBits(system_events, SYSTEM_ON_BIT);
            ESP_LOGI(TAG, "system OFF");
            continue;
        }

        xEventGroupSetBits(system_events, SYSTEM_ON_BIT);
        ESP_LOGI(TAG, "system ON");
    }
}

static void ldr_task(void *arg)
{
    (void)arg;

    while (true) {
        (void)xEventGroupWaitBits(system_events, SYSTEM_ON_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

        uint16_t raw = 0;
        ESP_ERROR_CHECK(bsp_adc_read_raw(BSP_ADC_INPUT_LDR, &raw));
        (void)xQueueSend(light_queue, &raw, portMAX_DELAY);

        vTaskDelay(pdMS_TO_TICKS(LDR_PERIOD_MS));
    }
}

static void servo_task(void *arg)
{
    (void)arg;

    while (true) {
        uint16_t raw = 0;
        (void)xQueueReceive(light_queue, &raw, portMAX_DELAY);

        uint8_t angle_deg = light_to_angle(raw);
        ESP_ERROR_CHECK(bsp_servo_set_angle(angle_deg));

        (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
        status.light_raw = raw;
        status.angle_deg = angle_deg;
        (void)xSemaphoreGive(status_mutex);

        (void)xQueueSend(angle_queue, &angle_deg, portMAX_DELAY);
    }
}

static void alarm_task(void *arg)
{
    (void)arg;

    while (true) {
        uint8_t angle_deg = 0;
        BaseType_t received = xQueueReceive(angle_queue, &angle_deg, pdMS_TO_TICKS(ALARM_TIMEOUT_MS));

        if (received != pdPASS) {
            set_alarm(0, 0, "apagado");
            continue;
        }

        if ((angle_deg <= ALARM_TOLERANCE_DEG) || (angle_deg >= (BSP_SERVO_ANGLE_MAX_DEG - ALARM_TOLERANCE_DEG))) {
            set_alarm(BSP_RGB_LED_BRIGHTNESS_MAX, 0, "rojo");
            continue;
        }

        if ((angle_deg >= (ALARM_CENTER_DEG - ALARM_TOLERANCE_DEG))
            && (angle_deg <= (ALARM_CENTER_DEG + ALARM_TOLERANCE_DEG))) {
            set_alarm(0, BSP_RGB_LED_BRIGHTNESS_MAX, "verde");
            continue;
        }

        set_alarm(0, 0, "apagado");
    }
}

static void oled_task(void *arg)
{
    (void)arg;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(OLED_PERIOD_MS));

        EventBits_t bits = xEventGroupGetBits(system_events);

        if ((bits & SYSTEM_ON_BIT) == 0) {
            show_lines(off_lines);
            continue;
        }

        (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
        system_status_t current = status;
        (void)xSemaphoreGive(status_mutex);

        char light_text[OLED_TEXT_SIZE];
        char angle_text[OLED_TEXT_SIZE];
        char led_text[OLED_TEXT_SIZE];
        (void)snprintf(light_text, sizeof(light_text), "Luz:   %u", (unsigned int)current.light_raw);
        (void)snprintf(angle_text, sizeof(angle_text), "Servo: %u grados", (unsigned int)current.angle_deg);
        (void)snprintf(led_text, sizeof(led_text), "LED:   %s", current.led_text);

        const char *lines[BSP_DISPLAY_LINE_COUNT] = {"SISTEMA ON", NULL, light_text, angle_text, led_text};
        show_lines(lines);
    }
}

esp_err_t system_tasks_start(void)
{
    system_events = xEventGroupCreate();

    if (system_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    light_queue = xQueueCreate(QUEUE_LENGTH, sizeof(uint16_t));

    if (light_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    angle_queue = xQueueCreate(QUEUE_LENGTH, sizeof(uint8_t));

    if (angle_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    status_mutex = xSemaphoreCreateMutex();

    if (status_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    BaseType_t created = xTaskCreate(button_task, "button", TASK_STACK_BYTES, NULL, BUTTON_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(alarm_task, "alarm", TASK_STACK_BYTES, NULL, ALARM_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(servo_task, "servo", TASK_STACK_BYTES, NULL, SERVO_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(ldr_task, "ldr", TASK_STACK_BYTES, NULL, LDR_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(oled_task, "oled", TASK_STACK_BYTES, NULL, OLED_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}
