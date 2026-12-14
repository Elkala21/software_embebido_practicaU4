/**
 * @file bsp_adc.c
 * @brief ADC driver: converts the voltage of a pin into a number.
 *
 * @details The ESP32 has two ADC units and each one has several channels; each channel is
 * wired to a fixed pin. This driver uses the oneshot mode: one conversion each time it is
 * asked for.
 */
#include "bsp_adc.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_config.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

/* Becomes true once the ADC has been configured */
static bool initialized = false;

/* The ADC unit, used by every reading */
static adc_oneshot_unit_handle_t unit = NULL;

/* Table with the ADC channel of each input */
static const adc_channel_t channels[BSP_ADC_INPUT_COUNT] = {
    [BSP_ADC_INPUT_LDR] = BSP_ADC_LDR_CHANNEL,
};

/* Configures the channel of one input */
/**
 * @details Fields:
 * - atten: attenuation, reduces the voltage before measuring it. It sets the input range.
 * - bitwidth: number of bits of the result, 12 bits = 0 to 4095.
 *
 * @param[in] input Input to configure.
 * @return ESP_OK or the ADC error code.
 */
static esp_err_t channel_configuration(bsp_adc_input_t input)
{
    adc_oneshot_chan_cfg_t channel_cfg = {
        .atten      = BSP_ADC_ATTENUATION,
        .bitwidth   = BSP_ADC_BITWIDTH,
    };

    return adc_oneshot_config_channel(unit, channels[input], &channel_cfg);
}

/* Creates the ADC unit and configures its inputs, only the first time */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * 1. If it was already initialized, there is nothing to do.
 * 2. Creates the unit and saves its handle, which every reading needs.
 * 3. Configures the channel of each input.
 */
esp_err_t bsp_adc_init(void)
{
    /* Already configured: nothing to do */
    if (initialized == true) {
        return ESP_OK;
    }

    /* ADC unit */
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = BSP_ADC_UNIT,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &unit);

    if (err != ESP_OK) {
        return err;
    }

    /* One channel per input */
    for (bsp_adc_input_t input = 0; input < BSP_ADC_INPUT_COUNT; input++) {
        err = channel_configuration(input);

        if (err != ESP_OK) {
            return err;
        }
    }

    initialized = true;

    return ESP_OK;
}

/* Reads one input several times and returns the average */
/**
 * @details Input: input (which one). Outputs: raw and the returned error code.
 *
 * 1. Checks that the driver is initialized and that the arguments are valid.
 * 2. Adds BSP_ADC_SAMPLE_COUNT readings. Example with 4 readings:
 *    2000 + 2010 + 1990 + 2004 = 8004.
 * 3. Divides by the number of readings: 8004 / 4 = 2001.
 *
 * sum is 32 bits because 16 readings of 4095 add up to 65520, close to the limit of 16 bits.
 * The average is never above 4095, so it fits in a uint16_t.
 */
esp_err_t bsp_adc_read_raw(bsp_adc_input_t input, uint16_t *raw)
{
    /* bsp_adc_init() must be called first */
    if (initialized == false) {
        return ESP_ERR_INVALID_STATE;
    }

    /* The input must exist and there must be a place to write the result */
    if ((input >= BSP_ADC_INPUT_COUNT) || (raw == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t sum = 0;

    /* Add the readings */
    for (uint32_t sample_i = 0; sample_i < BSP_ADC_SAMPLE_COUNT; sample_i++) {
        int sample = 0;
        esp_err_t err = adc_oneshot_read(unit, channels[input], &sample);

        if (err != ESP_OK) {
            return err;
        }

        sum = sum + (uint32_t)sample;
    }

    /* Average */
    *raw = (uint16_t)(sum / BSP_ADC_SAMPLE_COUNT);

    return ESP_OK;
}
