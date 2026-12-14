#include "system_tasks.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_adc.h"
#include "bsp_button.h"
#include "bsp_servo.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define SYSTEM_ON_BIT           (1U << 0)

#define TASK_STACK_BYTES        4096
#define BUTTON_TASK_PRIORITY    5
#define SERVO_TASK_PRIORITY     4
#define LDR_TASK_PRIORITY       3

#define LDR_PERIOD_MS           50
#define LDR_RAW_DARK            200
#define LDR_RAW_BRIGHT          3900

#define QUEUE_LENGTH            5

static const char *TAG = "system";

static EventGroupHandle_t system_events = NULL;
static QueueHandle_t light_queue = NULL;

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

    BaseType_t created = xTaskCreate(button_task, "button", TASK_STACK_BYTES, NULL, BUTTON_TASK_PRIORITY, NULL);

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

    return ESP_OK;
}
