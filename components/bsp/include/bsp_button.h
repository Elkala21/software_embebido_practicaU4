/**
 * @file bsp_button.h
 * @brief Button driver: lets a task sleep until the button is pressed.
 */
#ifndef BSP_BUTTON_H
#define BSP_BUTTON_H

#include "esp_err.h"

/* Prepares the button pin and its interrupt */
/**
 * @brief Configures the pin, the semaphore and the interrupt. Safe to call more than once.
 *
 * @return ESP_OK if it is ready (or already was), ESP_ERR_NO_MEM if the semaphore could not
 * be created, or the GPIO error code.
 */
esp_err_t bsp_button_init(void);

/* Sleeps until the button is pressed */
/**
 * @brief Blocks the calling task, without using the CPU, until there is a valid press.
 * Holding the button counts as one press. Call it from a single task.
 *
 * @return
 *  - ESP_OK: the button was pressed.
 *  - ESP_ERR_INVALID_STATE: bsp_button_init() has not been called.
 */
esp_err_t bsp_button_wait_press(void);

#endif /* BSP_BUTTON_H */
