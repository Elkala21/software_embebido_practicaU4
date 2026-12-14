#include "system_tasks.h"
#include <stdbool.h>
#include <stddef.h>
#include "bsp_button.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#define SYSTEM_ON_BIT           (1U << 0)

#define TASK_STACK_BYTES        4096
#define BUTTON_TASK_PRIORITY    5

static const char *TAG = "system";

static EventGroupHandle_t system_events = NULL;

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

esp_err_t system_tasks_start(void)
{
    system_events = xEventGroupCreate();

    if (system_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    BaseType_t created = xTaskCreate(button_task, "button", TASK_STACK_BYTES, NULL, BUTTON_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}
