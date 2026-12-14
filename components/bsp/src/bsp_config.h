/**
 * @file bsp_config.h
 * @brief Pins and settings of the board. Private to the bsp component.
 */
#ifndef BSP_CONFIG_H
#define BSP_CONFIG_H

#include <stdbool.h>
#include "driver/gpio.h"
#include "driver/i2c_types.h"
#include "driver/ledc.h"
#include "hal/adc_types.h"

/* RGB LED pins */
/**
 * @details GPIO12 (green) is a strapping pin (flash voltage select). With
 * a common cathode LED the channel can only pull it low, which selects 3.3 V flash, the
 * DevKit default.
 */
#define BSP_RGB_LED_RED_GPIO                GPIO_NUM_13
#define BSP_RGB_LED_GREEN_GPIO              GPIO_NUM_12
#define BSP_RGB_LED_BLUE_GPIO               GPIO_NUM_14

/* One PWM channel per color, so each one has its own brightness */
#define BSP_RGB_LED_RED_LEDC_CHANNEL        LEDC_CHANNEL_0
#define BSP_RGB_LED_GREEN_LEDC_CHANNEL      LEDC_CHANNEL_1
#define BSP_RGB_LED_BLUE_LEDC_CHANNEL       LEDC_CHANNEL_2

/* Low speed mode: the only LEDC mode available on every ESP32 variant */
#define BSP_RGB_LED_LEDC_SPEED_MODE         LEDC_LOW_SPEED_MODE
/* One timer shared by the three channels: all colors need the same frequency */
#define BSP_RGB_LED_LEDC_TIMER              LEDC_TIMER_0
/* 5 kHz: far above the ~100 Hz the eye can perceive as flicker */
#define BSP_RGB_LED_LEDC_FREQ_HZ            5000
/* 8 bits: 256 duty steps, matching the 0-255 brightness range 1:1 */
#define BSP_RGB_LED_LEDC_RESOLUTION         LEDC_TIMER_8_BIT
/* Largest duty: 2^8 - 1 = 255 (1U << 8 is 2^8) */
#define BSP_RGB_LED_LEDC_DUTY_MAX           ((1U << BSP_RGB_LED_LEDC_RESOLUTION) - 1U)

/* false = common cathode (wired LED), true = common anode (LEDC inverts the PWM output) */
#define BSP_RGB_LED_COMMON_ANODE            false

/* Servo signal pin: output-capable, no strapping or flash function, so it cannot affect boot */
#define BSP_SERVO_GPIO                      GPIO_NUM_18

/* MCPWM unit used by the servo */
/**
 * @details MCPWM instead of LEDC: on the ESP32, ledc_update_duty() waits until the previous
 * duty took effect (end of a 20 ms servo period), which blocks the CPU. MCPWM applies the new
 * value at the next period without waiting. The ESP32 has two groups; 0 is enough for one
 * servo.
 */
#define BSP_SERVO_MCPWM_GROUP               0
/* 1 MHz: 1 tick = 1 us, so the compare value is the pulse width in microseconds */
#define BSP_SERVO_MCPWM_RESOLUTION_HZ       1000000
/* 50 Hz (20 ms frame): standard refresh rate for analog servos like the SG90 */
#define BSP_SERVO_FREQ_HZ                   50
/* Counts in one period: 1000000 / 50 = 20000 counts = 20 ms */
#define BSP_SERVO_PERIOD_TICKS              (BSP_SERVO_MCPWM_RESOLUTION_HZ / BSP_SERVO_FREQ_HZ)

/* Pulse widths for 0 and 180 degrees */
/**
 * @details Defaults of the Arduino Servo library. The SG90 nominal 1000-2000 us only covers
 * ~90 degrees.
 */
#define BSP_SERVO_PULSE_MIN_US              544
#define BSP_SERVO_PULSE_MAX_US              2400

/* Button pin: wired to GND, with the internal pull-up, so it reads 0 while pressed */
#define BSP_BUTTON_GPIO                     GPIO_NUM_17
/* 30 ms: longer than the usual contact bounce (5-20 ms), short enough to feel instant */
#define BSP_BUTTON_DEBOUNCE_MS              30

/* ADC unit: 1, because unit 2 is shared with the WiFi */
#define BSP_ADC_UNIT                        ADC_UNIT_1
/* LDR input: channel 6 of unit 1 is wired to GPIO34, an input-only pin */
#define BSP_ADC_LDR_CHANNEL                 ADC_CHANNEL_6
/* 12 dB: the widest input range, up to ~3.1 V, because the LDR divider works with 3.3 V */
#define BSP_ADC_ATTENUATION                 ADC_ATTEN_DB_12
/* 12 bits: the maximum of the ESP32, readings from 0 to 4095 */
#define BSP_ADC_BITWIDTH                    ADC_BITWIDTH_12
/* 16 readings per average: reduces the noise and takes less than 2 ms */
#define BSP_ADC_SAMPLE_COUNT                16

/* Display pins: the usual I2C pins of the DevKit (21 and 22), swapped to fit the wiring */
#define BSP_DISPLAY_SDA_GPIO                GPIO_NUM_22
#define BSP_DISPLAY_SCL_GPIO                GPIO_NUM_21
/* I2C unit used by the display: the first of the two of the ESP32 */
#define BSP_DISPLAY_I2C_PORT                I2C_NUM_0
/* Usual address of the SSD1306 modules */
#define BSP_DISPLAY_I2C_ADDRESS             0x3C
/* 400 kHz: the maximum of the SSD1306; a full screen takes ~35 ms (measured) */
#define BSP_DISPLAY_I2C_FREQ_HZ             400000
/* 50 ms: far above the ~1 ms of one transfer, so only a blocked bus reaches it */
#define BSP_DISPLAY_I2C_TIMEOUT_MS          50
/* Ignores pulses shorter than 7 clock cycles: value used by the ESP-IDF examples */
#define BSP_DISPLAY_I2C_GLITCH_FILTER       7

#endif /* BSP_CONFIG_H */
