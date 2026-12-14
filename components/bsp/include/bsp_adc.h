/**
 * @file bsp_adc.h
 * @brief ADC driver: reads the analog inputs of the board.
 */
#ifndef BSP_ADC_H
#define BSP_ADC_H

#include <stdint.h>
#include "esp_err.h"

/* Largest reading: 12 bits, 2^12 - 1 = 4095 */
#define BSP_ADC_RAW_MAX     4095

/* Analog inputs of the board; COUNT is the number of inputs, used by loops and tables */
typedef enum {
    BSP_ADC_INPUT_LDR,
    BSP_ADC_INPUT_COUNT,
} bsp_adc_input_t;

/* Prepares the ADC and its inputs */
/**
 * @brief Configures the ADC unit and every input. Safe to call more than once.
 *
 * @return ESP_OK if it is ready (or already was), or the ADC error code.
 */
esp_err_t bsp_adc_init(void);

/* Reads one input */
/**
 * @brief Reads an input several times and returns the average, which reduces the noise.
 *
 * @param[in] input Input to read.
 * @param[out] raw Average reading, from 0 (0 V) to BSP_ADC_RAW_MAX (about 3.1 V or more). It
 * only changes when the function returns ESP_OK.
 * @return
 *  - ESP_OK: reading available in raw.
 *  - ESP_ERR_INVALID_STATE: bsp_adc_init() has not been called.
 *  - ESP_ERR_INVALID_ARG: input out of range or raw is NULL.
 *  - Any other: ADC error code.
 */
esp_err_t bsp_adc_read_raw(bsp_adc_input_t input, uint16_t *raw);

#endif /* BSP_ADC_H */
