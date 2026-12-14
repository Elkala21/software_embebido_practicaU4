/**
 * @file main.c
 * @brief Program entry point: prepares the board and starts the tasks of the system.
 */
#include "bsp.h"
#include "esp_err.h"
#include "esp_log.h"
#include "system_tasks.h"

/* Name shown in the serial monitor next to every message of this file */
static const char *TAG = "main";

/* Entry point: initializes the hardware and creates the tasks */
/**
 * @details ESP-IDF calls app_main() from its own FreeRTOS task. When app_main() returns, that
 * task is deleted and the ones created by system_tasks_start() keep running.
 *
 * Inputs: none. Outputs: none, errors are only reported in the serial monitor.
 */
void app_main(void)
{
    /* Configure all the hardware */
    esp_err_t err = bsp_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bsp_init failed: %s", esp_err_to_name(err));
        return;
    }

    /* Create the tasks */
    err = system_tasks_start();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "system_tasks_start failed: %s", esp_err_to_name(err));
    }
}
