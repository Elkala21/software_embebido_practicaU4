/**
 * @file main.c
 * @brief Temporary LDR test: shows the reading, to find its values in the dark and with light.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "bsp.h"
#include "bsp_adc.h"
#include "bsp_display.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Time between two readings: 4 per second, easy to follow in the monitor */
#define TEST_PERIOD_MS      250
/* One display line plus the end of the string */
#define TEST_TEXT_SIZE      (BSP_DISPLAY_LINE_CHARS + 1)

/* Name shown in the serial monitor next to every message of this file */
static const char *TAG = "main";

/* Entry point: initializes the hardware and shows the LDR reading forever */
void app_main(void)
{
    /* Configure all the hardware */
    esp_err_t err = bsp_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bsp_init failed: %s", esp_err_to_name(err));
        return;
    }

    while (true) {
        uint16_t raw = 0;
        ESP_ERROR_CHECK(bsp_adc_read_raw(BSP_ADC_INPUT_LDR, &raw));
        ESP_LOGI(TAG, "ldr raw %u", (unsigned int)raw);

        /* The same value in the display */
        char text[TEST_TEXT_SIZE];
        (void)snprintf(text, sizeof(text), "raw %u", (unsigned int)raw);
        const char *lines[BSP_DISPLAY_LINE_COUNT] = {"LDR test", text};
        err = bsp_display_write_lines(lines);

        if (err != ESP_OK) {
            ESP_LOGW(TAG, "display not responding: %s", esp_err_to_name(err));
        }

        vTaskDelay(pdMS_TO_TICKS(TEST_PERIOD_MS));
    }
}
