/**
 * @file bsp_button.c
 * @brief Button driver: a GPIO interrupt wakes up the waiting task with a binary semaphore.
 *
 * @details The button connects the pin to GND and the internal pull-up keeps it high, so the
 * pin reads 1 when released and 0 when pressed. Pressing it produces a falling edge (1 to 0).
 */
#include "bsp_button.h"
#include <stdbool.h>
#include <stddef.h>
#include "bsp_config.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* Level of the pin while the button is pressed */
#define BUTTON_PRESSED_LEVEL    0
/* Default options of the GPIO interrupt service */
#define BUTTON_ISR_FLAGS        0

/* Becomes true once the button has been configured */
static bool initialized = false;

/* Given by the interrupt, taken by the task that waits for the button */
static SemaphoreHandle_t press_semaphore = NULL;

/* Interrupt: runs on each falling edge and wakes up the waiting task */
/**
 * @details An interrupt stops whatever the CPU is doing, so it must be very short: it only
 * gives the semaphore and the task does the rest. Only the FreeRTOS functions made for
 * interrupts (FromISR) can be used here, because they never wait.
 *
 * - IRAM_ATTR: keeps the function in RAM, so it starts without reading the flash.
 * - task_woken: FreeRTOS sets it to pdTRUE if the woken task has more priority than the
 *   interrupted one. portYIELD_FROM_ISR() then switches to it right away.
 *
 * @param[in] arg Not used; the GPIO driver requires it.
 */
static void IRAM_ATTR button_isr(void *arg)
{
    (void)arg;

    BaseType_t task_woken = pdFALSE;
    xSemaphoreGiveFromISR(press_semaphore, &task_woken);
    portYIELD_FROM_ISR(task_woken);
}

/* Configures the pin as an input with interrupt */
/**
 * @details Fields:
 * - pin_bit_mask: one bit per pin; 1ULL << 17 selects GPIO17.
 * - mode: input.
 * - pull_up_en: internal resistor to 3.3 V, so no external one is needed.
 * - intr_type: NEGEDGE, interrupt when the pin goes from 1 to 0.
 *
 * @return ESP_OK or the GPIO error code.
 */
static esp_err_t pin_configuration(void)
{
    gpio_config_t pin_cfg = {
        .pin_bit_mask   = 1ULL << BSP_BUTTON_GPIO,
        .mode           = GPIO_MODE_INPUT,
        .pull_up_en     = GPIO_PULLUP_ENABLE,
        .pull_down_en   = GPIO_PULLDOWN_DISABLE,
        .intr_type      = GPIO_INTR_NEGEDGE,
    };

    return gpio_config(&pin_cfg);
}

/* Creates the semaphore and configures the pin and the interrupt, only the first time */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * The semaphore is created first, because the interrupt uses it. gpio_install_isr_service()
 * prepares the interrupts of all the pins and gpio_isr_handler_add() connects this pin to
 * button_isr().
 */
esp_err_t bsp_button_init(void)
{
    /* Already configured: nothing to do */
    if (initialized == true) {
        return ESP_OK;
    }

    /* Semaphore: starts empty, so the first wait sleeps */
    press_semaphore = xSemaphoreCreateBinary();

    if (press_semaphore == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Input pin */
    esp_err_t err = pin_configuration();
    if (err != ESP_OK) {
        return err;
    }

    /* Interrupt service shared by all the pins */
    err = gpio_install_isr_service(BUTTON_ISR_FLAGS);

    if (err != ESP_OK) {
        return err;
    }

    /* Interrupt of this pin */
    err = gpio_isr_handler_add(BSP_BUTTON_GPIO, button_isr, NULL);

    if (err != ESP_OK) {
        return err;
    }

    initialized = true;

    return ESP_OK;
}

/* Sleeps until there is a valid press */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * The contacts of a button bounce for a few ms, so one press produces several edges:
 * 1. Sleeps until the interrupt gives the semaphore. portMAX_DELAY = no time limit.
 * 2. Waits 30 ms until the contacts are stable.
 * 3. Empties the semaphore (wait time 0), in case the bounces gave it again. Without this,
 *    one press could count as two. Its result does not matter.
 * 4. If the pin is still low, it is a real press. Otherwise it was the bounce of a release or
 *    noise, and it waits again.
 */
esp_err_t bsp_button_wait_press(void)
{
    /* bsp_button_init() must be called first */
    if (initialized == false) {
        return ESP_ERR_INVALID_STATE;
    }

    while (true) {
        /* Sleep until the interrupt */
        (void)xSemaphoreTake(press_semaphore, portMAX_DELAY);
        /* Let the contacts settle */
        vTaskDelay(pdMS_TO_TICKS(BSP_BUTTON_DEBOUNCE_MS));
        /* Forget the bounces */
        (void)xSemaphoreTake(press_semaphore, 0);

        /* Still pressed: valid */
        if (gpio_get_level(BSP_BUTTON_GPIO) == BUTTON_PRESSED_LEVEL) {
            return ESP_OK;
        }
    }
}
