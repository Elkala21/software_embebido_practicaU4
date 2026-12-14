/**
 * @file bsp_servo.c
 * @brief Servo driver based on MCPWM, the ESP32 peripheral that generates PWM for motors.
 *
 * @details A servo expects one pulse every 20 ms and the pulse width sets the angle:
 * 544 us = 0 degrees, 2400 us = 180 degrees. Pieces of MCPWM used:
 * - Timer: counts from 0 to 20000 us and starts again.
 * - Operator: groups the comparator and the generator and connects them to the timer.
 * - Comparator: holds the number at which the pulse ends.
 * - Generator: drives the pin high or low.
 *
 * A handle is a reference to a piece created by the ESP-IDF driver; it is used later to tell
 * the driver which piece to act on.
 */
#include "bsp_servo.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_config.h"
#include "driver/mcpwm_prelude.h"
#include "esp_err.h"

/* Becomes true once the servo has been configured */
static bool initialized = false;

/* Its compare value is the pulse width of the servo */
static mcpwm_cmpr_handle_t comparator = NULL;

/* Converts an angle (0-180) to a pulse width in microseconds */
/**
 * @details Rule of three between the pulses of 0 and 180 degrees:
 * pulse = 544 + angle x (2400 - 544) / 180. Example for 90 degrees:
 * 544 + 90 x 1856 / 180 = 1472 us.
 *
 * @param[in] angle_deg From 0 to 180.
 * @return Pulse width in microseconds.
 */
static uint32_t angle_to_pulse_us(uint8_t angle_deg)
{
    /* Widened to 32 bits so the product cannot overflow before the division */
    return BSP_SERVO_PULSE_MIN_US
           + (((uint32_t)angle_deg * (BSP_SERVO_PULSE_MAX_US - BSP_SERVO_PULSE_MIN_US)) / BSP_SERVO_ANGLE_MAX_DEG);
}

/* Creates the timer that sets the 20 ms period */
/**
 * @details Fields:
 * - group_id: which of the two MCPWM units of the ESP32 to use.
 * - clk_src: default clock source.
 * - resolution_hz: 1 MHz, so each count is 1 us.
 * - period_ticks: 20000 counts = 20 ms = 50 Hz.
 * - count_mode: counts up from 0 and starts again.
 *
 * @param[out] timer Handle of the created timer. It is a pointer so the function can hand
 * the timer back, because the return value is used for the error.
 * @return ESP_OK or the MCPWM error code.
 */
static esp_err_t timer_configuration(mcpwm_timer_handle_t *timer)
{
    mcpwm_timer_config_t timer_cfg = {
        .group_id       = BSP_SERVO_MCPWM_GROUP,
        .clk_src        = MCPWM_TIMER_CLK_SRC_DEFAULT,
        .resolution_hz  = BSP_SERVO_MCPWM_RESOLUTION_HZ,
        .period_ticks   = BSP_SERVO_PERIOD_TICKS,
        .count_mode     = MCPWM_TIMER_COUNT_MODE_UP,
    };

    return mcpwm_new_timer(&timer_cfg, timer);
}

/* Creates the operator and connects it to the timer */
/**
 * @details The operator must be in the same group as the timer. *oper is the handle stored
 * at the address received in oper.
 *
 * @param[in] timer Timer created by timer_configuration().
 * @param[out] oper Handle of the created operator.
 * @return ESP_OK or the MCPWM error code.
 */
static esp_err_t operator_configuration(mcpwm_timer_handle_t timer, mcpwm_oper_handle_t *oper)
{
    mcpwm_operator_config_t operator_cfg = {
        .group_id = BSP_SERVO_MCPWM_GROUP,
    };

    /* Create the operator */
    esp_err_t err = mcpwm_new_operator(&operator_cfg, oper);
    if (err != ESP_OK) {
        return err;
    }

    /* Connect it to the timer, so it follows its count */
    return mcpwm_operator_connect_timer(*oper, timer);
}

/* Creates the comparator and the generator and defines the pulse */
/**
 * @details How it works:
 * 1. Creates the comparator, which bsp_servo_set_angle() uses later. Its first value is the
 *    pulse of 0 degrees.
 * 2. Creates the generator and assigns the servo pin to it.
 * 3. Defines two rules that the hardware repeats without using the CPU:
 *    - timer at 0 (TIMER_EVENT_EMPTY): pin high, the pulse starts.
 *    - timer = compare value: pin low, the pulse ends.
 *
 * update_cmp_on_tez (TEZ = timer equals zero): a new compare value is kept aside and the
 * hardware applies it when the timer returns to 0. A pulse is never cut in half and the CPU
 * does not wait.
 *
 * @param[in] oper Operator created by operator_configuration().
 * @return ESP_OK or the MCPWM error code.
 */
static esp_err_t output_configuration(mcpwm_oper_handle_t oper)
{
    mcpwm_comparator_config_t comparator_cfg = {
        .flags.update_cmp_on_tez = true,
    };

    /* Create the comparator, which decides when the pulse ends */
    esp_err_t err = mcpwm_new_comparator(oper, &comparator_cfg, &comparator);
    if (err != ESP_OK) {
        return err;
    }

    /* Initial position: 0 degrees */
    err = mcpwm_comparator_set_compare_value(comparator, angle_to_pulse_us(0));

    if (err != ESP_OK) {
        return err;
    }

    /* Create the generator, which drives the pin */
    mcpwm_generator_config_t generator_cfg = {
        .gen_gpio_num = BSP_SERVO_GPIO,
    };
    mcpwm_gen_handle_t generator = NULL;
    err = mcpwm_new_generator(oper, &generator_cfg, &generator);

    if (err != ESP_OK) {
        return err;
    }

    /* Start of the pulse: the pin goes high when the timer restarts at 0 */
    err = mcpwm_generator_set_action_on_timer_event(generator,
            MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH));

    if (err != ESP_OK) {
        return err;
    }

    /* End of the pulse: the pin goes low when the timer reaches the compare value */
    return mcpwm_generator_set_action_on_compare_event(generator,
            MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, comparator, MCPWM_GEN_ACTION_LOW));
}

/* Creates all the MCPWM pieces and starts the pulses, only the first time */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * 1. If it was already initialized, there is nothing to do.
 * 2. Creates the timer, the operator and the output.
 * 3. Enables the timer and starts it. START_NO_STOP: it runs until it is told to stop.
 *
 * timer and oper are local because they are not needed after the configuration.
 */
esp_err_t bsp_servo_init(void)
{
    /* Already configured: nothing to do */
    if (initialized == true) {
        return ESP_OK;
    }

    /* Timer: 20 ms period */
    mcpwm_timer_handle_t timer = NULL;
    esp_err_t err = timer_configuration(&timer);
    if (err != ESP_OK) {
        return err;
    }

    /* Operator connected to that timer */
    mcpwm_oper_handle_t oper = NULL;
    err = operator_configuration(timer, &oper);

    if (err != ESP_OK) {
        return err;
    }

    /* Comparator, generator and pin */
    err = output_configuration(oper);

    if (err != ESP_OK) {
        return err;
    }

    /* Enable the timer: required before starting it */
    err = mcpwm_timer_enable(timer);

    if (err != ESP_OK) {
        return err;
    }

    /* Start counting: from here on the servo receives pulses */
    err = mcpwm_timer_start_stop(timer, MCPWM_TIMER_START_NO_STOP);

    if (err != ESP_OK) {
        return err;
    }

    initialized = true;

    return ESP_OK;
}

/* Moves the servo to the given angle */
/**
 * @details Input: angle_deg (0-180). Outputs: the pulse on the servo pin and the returned
 * error code.
 *
 * 1. Checks that the driver is initialized and that the angle is in range.
 * 2. Converts the angle to a pulse width and writes it in the comparator.
 */
esp_err_t bsp_servo_set_angle(uint8_t angle_deg)
{
    /* bsp_servo_init() must be called first */
    if (initialized == false) {
        return ESP_ERR_INVALID_STATE;
    }

    /* The angle must be 0-180 */
    if (angle_deg > BSP_SERVO_ANGLE_MAX_DEG) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 1 timer tick = 1 us, so the pulse width in us is directly the compare value */
    return mcpwm_comparator_set_compare_value(comparator, angle_to_pulse_us(angle_deg));
}
