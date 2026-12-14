/**
 * @file bsp_rgb_led.h
 * @brief RGB LED driver: controls the brightness of each color.
 */
#ifndef BSP_RGB_LED_H
#define BSP_RGB_LED_H

#include <stdint.h>
#include "esp_err.h"

/* Maximum brightness: 255, the largest value a uint8_t can hold */
#define BSP_RGB_LED_BRIGHTNESS_MAX  UINT8_MAX

/* Colors of the LED; COUNT is the number of colors, used by loops and tables */
typedef enum {
    BSP_RGB_LED_CHANNEL_RED,
    BSP_RGB_LED_CHANNEL_GREEN,
    BSP_RGB_LED_CHANNEL_BLUE,
    BSP_RGB_LED_CHANNEL_COUNT,
} bsp_rgb_led_channel_t;

/* Prepares the LED; every color starts off */
/**
 * @brief Configures the PWM of the three colors. Safe to call more than once.
 *
 * @return ESP_OK if it is ready (or already was), or the LEDC error code.
 */
esp_err_t bsp_rgb_led_init(void);

/* Sets the brightness of one color */
/**
 * @brief Changes the brightness of one color without affecting the others.
 *
 * @param[in] channel Color to change.
 * @param[in] brightness From 0 (off) to BSP_RGB_LED_BRIGHTNESS_MAX (fully on).
 * @return
 *  - ESP_OK: brightness changed.
 *  - ESP_ERR_INVALID_STATE: bsp_rgb_led_init() has not been called.
 *  - ESP_ERR_INVALID_ARG: channel out of range, nothing is changed.
 */
esp_err_t bsp_rgb_led_set_channel(bsp_rgb_led_channel_t channel, uint8_t brightness);

#endif /* BSP_RGB_LED_H */
