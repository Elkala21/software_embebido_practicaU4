/**
 * @file bsp_rgb_led.c
 * @brief RGB LED driver based on LEDC, the ESP32 peripheral that generates PWM for LEDs.
 */
#include "bsp_rgb_led.h"
#include <stdbool.h>
#include <stdint.h>
#include "bsp_config.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"

/* Hardware used by one color: its pin and its PWM channel */
typedef struct {
    gpio_num_t      gpio;
    ledc_channel_t  ledc_channel;
} bsp_rgb_led_output_t;

/* Becomes true once the LED has been configured */
static bool initialized = false;

/* Table with the pin and the PWM channel of each color */
static const bsp_rgb_led_output_t outputs[BSP_RGB_LED_CHANNEL_COUNT] = {
    [BSP_RGB_LED_CHANNEL_RED]   = {.gpio = BSP_RGB_LED_RED_GPIO,   .ledc_channel = BSP_RGB_LED_RED_LEDC_CHANNEL},
    [BSP_RGB_LED_CHANNEL_GREEN] = {.gpio = BSP_RGB_LED_GREEN_GPIO, .ledc_channel = BSP_RGB_LED_GREEN_LEDC_CHANNEL},
    [BSP_RGB_LED_CHANNEL_BLUE]  = {.gpio = BSP_RGB_LED_BLUE_GPIO,  .ledc_channel = BSP_RGB_LED_BLUE_LEDC_CHANNEL},
};

/* Configures the timer that sets the PWM frequency */
/**
 * @details Inputs: none, the values come from bsp_config.h.
 *
 * The timer defines how fast the PWM repeats; the three colors share it. Fields:
 * - speed_mode: group of LEDC hardware to use (low speed).
 * - duty_resolution: number of duty steps, 8 bits = 256.
 * - timer_num: which of the LEDC timers to use.
 * - freq_hz: PWM frequency, 5 kHz.
 * - clk_cfg: LEDC_AUTO_CLK lets the driver choose a clock that can reach that frequency.
 *
 * @return ESP_OK or the LEDC error code.
 */
static esp_err_t timer_configuration(void)
{
    ledc_timer_config_t timer_cfg = {
        .speed_mode         = BSP_RGB_LED_LEDC_SPEED_MODE,
        .duty_resolution    = BSP_RGB_LED_LEDC_RESOLUTION,
        .timer_num          = BSP_RGB_LED_LEDC_TIMER,
        .freq_hz            = BSP_RGB_LED_LEDC_FREQ_HZ,
        .clk_cfg            = LEDC_AUTO_CLK,
    };

    return ledc_timer_config(&timer_cfg);
}

/* Connects one color to its pin and its PWM channel, starting off */
/**
 * @details The channel is the output: it takes the timer signal and sends it to a pin with
 * its own duty. Fields:
 * - gpio_num / channel: taken from the outputs table.
 * - timer_sel: the timer configured in timer_configuration().
 * - duty: 0, so the LED starts off.
 * - hpoint: 0, the pulse starts at the beginning of the period.
 * - intr_type: no interrupts, nothing has to be notified.
 * - output_invert: true only for common anode LEDs, which turn on with a low level.
 *
 * @param[in] channel Color to configure.
 * @return ESP_OK or the LEDC error code.
 */
static esp_err_t channel_configuration(bsp_rgb_led_channel_t channel)
{
    ledc_channel_config_t channel_cfg = {
        .gpio_num   = outputs[channel].gpio,
        .speed_mode = BSP_RGB_LED_LEDC_SPEED_MODE,
        .channel    = outputs[channel].ledc_channel,
        .timer_sel  = BSP_RGB_LED_LEDC_TIMER,
        .duty       = 0,
        .hpoint     = 0,
        .intr_type  = LEDC_INTR_DISABLE,
        .flags      = {
            .output_invert = BSP_RGB_LED_COMMON_ANODE,
        },
    };

    return ledc_channel_config(&channel_cfg);
}

/* Converts brightness (0-255) to PWM duty */
/**
 * @details Rule of three: duty = brightness x maximum duty / maximum brightness.
 * With 8 bits both maximums are 255, so the result equals the input. The conversion keeps
 * the driver correct if the PWM resolution changes.
 *
 * @param[in] brightness From 0 to 255.
 * @return Duty in timer steps.
 */
static uint32_t brightness_to_duty(uint8_t brightness)
{
    /* Widened to 32 bits so the product cannot overflow before the division */
    return ((uint32_t)brightness * BSP_RGB_LED_LEDC_DUTY_MAX) / BSP_RGB_LED_BRIGHTNESS_MAX;
}

/* Configures the timer and the three colors, only the first time */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * 1. If it was already initialized, there is nothing to do.
 * 2. Configures the shared timer.
 * 3. Configures the channel of each color.
 * 4. Sets initialized to true, which allows bsp_rgb_led_set_channel() to work.
 */
esp_err_t bsp_rgb_led_init(void)
{
    /* Already configured: nothing to do */
    if (initialized == true) {
        return ESP_OK;
    }

    /* Timer shared by the three colors */
    esp_err_t err = timer_configuration();
    if (err != ESP_OK) {
        return err;
    }

    /* One PWM channel per color */
    for (bsp_rgb_led_channel_t channel = 0; channel < BSP_RGB_LED_CHANNEL_COUNT; channel++) {
        err = channel_configuration(channel);

        if (err != ESP_OK) {
            return err;
        }
    }

    initialized = true;

    return ESP_OK;
}

/* Changes the brightness of one color */
/**
 * @details Inputs: channel (color) and brightness (0-255). Outputs: the LED pin and the
 * returned error code.
 *
 * 1. Checks that the driver is initialized and that the color exists.
 * 2. ledc_set_duty() writes the new duty, but it is not applied yet.
 * 3. ledc_update_duty() applies it to the output.
 */
esp_err_t bsp_rgb_led_set_channel(bsp_rgb_led_channel_t channel, uint8_t brightness)
{
    /* bsp_rgb_led_init() must be called first */
    if (initialized == false) {
        return ESP_ERR_INVALID_STATE;
    }

    /* The color must exist, otherwise the table would be read out of bounds */
    if (channel >= BSP_RGB_LED_CHANNEL_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Write the new duty */
    esp_err_t err = ledc_set_duty(BSP_RGB_LED_LEDC_SPEED_MODE, outputs[channel].ledc_channel,
                                  brightness_to_duty(brightness));
    if (err != ESP_OK) {
        return err;
    }

    /* Apply it to the pin */
    return ledc_update_duty(BSP_RGB_LED_LEDC_SPEED_MODE, outputs[channel].ledc_channel);
}
