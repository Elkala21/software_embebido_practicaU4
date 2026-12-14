/**
 * @file bsp.h
 * @brief Board support package: one call that prepares all the hardware of the board.
 */
#ifndef BSP_H
#define BSP_H

#include "esp_err.h"

/* Initializes every board peripheral */
/**
 * @brief Initializes the RGB LED, the servo, the button, the ADC and the display. Safe to call
 * more than once.
 *
 * @return ESP_OK if everything is ready, or the error code of the driver that failed.
 */
esp_err_t bsp_init(void);

#endif /* BSP_H */
