/**
 * @file bsp.c
 * @brief Initializes all the hardware of the board.
 */
#include "bsp.h"
#include "bsp_adc.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_rgb_led.h"
#include "bsp_servo.h"
#include "esp_err.h"

/* Initializes the drivers one by one */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * It stops at the first driver that fails and returns its error, so main.c can report it.
 */
esp_err_t bsp_init(void)
{
    /* RGB LED */
    esp_err_t err = bsp_rgb_led_init();
    if (err != ESP_OK) {
        return err;
    }

    /* Servo */
    err = bsp_servo_init();

    if (err != ESP_OK) {
        return err;
    }

    /* Button */
    err = bsp_button_init();

    if (err != ESP_OK) {
        return err;
    }

    /* ADC */
    err = bsp_adc_init();

    if (err != ESP_OK) {
        return err;
    }

    /* OLED display */
    return bsp_display_init();
}
