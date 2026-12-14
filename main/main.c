/**
 * @file main.c
 * @brief Temporary wiring test: each press of the button moves to the next step.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_rgb_led.h"
#include "bsp_servo.h"
#include "esp_err.h"
#include "esp_log.h"

/* Number of steps of the test */
#define TEST_STEP_COUNT         3
/* Middle of the servo range */
#define TEST_ANGLE_CENTER_DEG   (BSP_SERVO_ANGLE_MAX_DEG / 2)

/* What each step shows: text, LED color and servo angle */
typedef struct {
    const char              *text;
    bsp_rgb_led_channel_t   color;
    uint8_t                 angle_deg;
} test_step_t;

/* Name shown in the serial monitor next to every message of this file */
static const char *TAG = "main";

/* Table with the steps of the test */
static const test_step_t steps[TEST_STEP_COUNT] = {
    {.text = "red, 0 deg",    .color = BSP_RGB_LED_CHANNEL_RED,   .angle_deg = 0},
    {.text = "green, 90 deg", .color = BSP_RGB_LED_CHANNEL_GREEN, .angle_deg = TEST_ANGLE_CENTER_DEG},
    {.text = "blue, 180 deg", .color = BSP_RGB_LED_CHANNEL_BLUE,  .angle_deg = BSP_SERVO_ANGLE_MAX_DEG},
};

/* Entry point: initializes the hardware and runs the wiring test */
void app_main(void)
{
    /* Configure all the hardware */
    esp_err_t err = bsp_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bsp_init failed: %s", esp_err_to_name(err));
        return;
    }

    size_t step = 0;

    while (true) {
        /* Show the current step in the monitor, the LED and the servo */
        ESP_LOGI(TAG, "%s", steps[step].text);
        ESP_ERROR_CHECK(bsp_rgb_led_set_channel(steps[step].color, BSP_RGB_LED_BRIGHTNESS_MAX));
        ESP_ERROR_CHECK(bsp_servo_set_angle(steps[step].angle_deg));

        /* And in the display; if it is disconnected, the rest of the test continues */
        const char *lines[BSP_DISPLAY_LINE_COUNT] = {"Wiring test", steps[step].text};
        err = bsp_display_write_lines(lines);

        if (err != ESP_OK) {
            ESP_LOGW(TAG, "display not responding: %s", esp_err_to_name(err));
        }

        /* Wait for the button, turn this color off and go to the next step */
        ESP_ERROR_CHECK(bsp_button_wait_press());
        ESP_ERROR_CHECK(bsp_rgb_led_set_channel(steps[step].color, 0));
        step = (step + 1) % TEST_STEP_COUNT;
    }
}
