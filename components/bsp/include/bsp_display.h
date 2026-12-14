/**
 * @file bsp_display.h
 * @brief OLED display driver: shows lines of text.
 */
#ifndef BSP_DISPLAY_H
#define BSP_DISPLAY_H

#include "esp_err.h"

/* Text that fits in the 128x64 display with a 6x10 pixel font */
#define BSP_DISPLAY_LINE_COUNT      6
#define BSP_DISPLAY_LINE_CHARS      21

/* Prepares the I2C bus and the display */
/**
 * @brief Configures the I2C bus and turns the display on. Safe to call more than once.
 *
 * @note A disconnected display does not make it fail: the error appears when writing.
 * @return ESP_OK if it is ready (or already was), or the I2C error code.
 */
esp_err_t bsp_display_init(void);

/* Replaces the whole screen with the given lines */
/**
 * @brief Writes every line of the display. It waits for the I2C transfer, about 35 ms. Call
 * it from a single task.
 *
 * @param[in] lines Text of each line. NULL leaves that line blank; longer lines are cut at
 * the edge of the screen.
 * @return
 *  - ESP_OK: screen updated.
 *  - ESP_ERR_INVALID_STATE: bsp_display_init() has not been called.
 *  - ESP_ERR_INVALID_ARG: lines is NULL.
 *  - Any other: I2C error, e.g. the display is disconnected.
 */
esp_err_t bsp_display_write_lines(const char *const lines[BSP_DISPLAY_LINE_COUNT]);

#endif /* BSP_DISPLAY_H */
