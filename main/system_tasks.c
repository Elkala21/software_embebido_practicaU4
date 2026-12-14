/**
 * @file system_tasks.c
 * @brief The five tasks of the system and what they use to communicate.
 *
 * @details
 * - button_task: turns the system on and off.
 * - ldr_task: reads the light.
 * - servo_task: moves the servo according to the light.
 * - alarm_task: turns on the LED according to the position of the servo.
 * - oled_task: shows the status of the system.
 *
 * Path of the data: ldr_task -> light_queue -> servo_task -> angle_queue -> alarm_task.
 */
#include "system_tasks.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "bsp_adc.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_rgb_led.h"
#include "bsp_servo.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* Bit 0 of the event group: 1 = system on, 0 = system off */
/**
 * @details It is a mask, because the event group functions receive masks and not bit numbers.
 * Another event would be 1U << 1.
 */
#define SYSTEM_ON_BIT           (1U << 0)

/* Memory reserved for each task: 4 KB, with margin for snprintf and the log */
#define TASK_STACK_BYTES        4096
/* Priorities: a higher number runs first */
/**
 * @details
 * - Button (5): the system must answer to it even if the other tasks are working.
 * - Servo and alarm (4): above the LDR, so each value is used as soon as it arrives and the
 *   queues stay almost empty.
 * - LDR (3): it produces the data.
 * - OLED (1): the slowest one, about 35 ms per screen, and the least urgent.
 */
#define BUTTON_TASK_PRIORITY    5
#define SERVO_TASK_PRIORITY     4
#define ALARM_TASK_PRIORITY     4
#define LDR_TASK_PRIORITY       3
#define OLED_TASK_PRIORITY      1

/* 50 ms: 20 readings per second; the servo accepts one angle every 20 ms */
#define LDR_PERIOD_MS           50
/* Readings that correspond to 0 and 180 degrees, measured with the LDR covered and with light */
/**
 * @details They depend on the light of the place: measure again if the system is moved.
 */
#define LDR_RAW_DARK            400
#define LDR_RAW_BRIGHT          3500

/* Margin of the alarms: 0-5 and 175-180 are the ends, 85-95 is the center */
#define ALARM_TOLERANCE_DEG     5
/* Center of the servo: 90 degrees */
#define ALARM_CENTER_DEG        (BSP_SERVO_ANGLE_MAX_DEG / 2)
/* 200 ms without angles = 4 readings missing: the system is off */
#define ALARM_TIMEOUT_MS        200

/* Pause between two screens; with the ~35 ms of drawing there are about 4 per second */
#define OLED_PERIOD_MS          200
/* One display line plus the end of the string */
#define OLED_TEXT_SIZE          (BSP_DISPLAY_LINE_CHARS + 1)

/* 5 values: 250 ms of margin if the task that receives them is late */
#define QUEUE_LENGTH            5

/* Latest status of the system, shown in the display */
typedef struct {
    uint16_t    light_raw;
    uint8_t     angle_deg;
    const char  *led_text;
} system_status_t;

/* Name shown in the serial monitor next to every message of this file */
static const char *TAG = "system";

/* Text of the display while the system is off; the other lines are NULL, so they are blank */
static const char *const off_lines[BSP_DISPLAY_LINE_COUNT] = {"SISTEMA OFF"};

/* Event group with the on/off state: written by button_task, read by ldr_task and oled_task */
static EventGroupHandle_t system_events = NULL;
/* LDR readings (uint16_t), from ldr_task to servo_task */
static QueueHandle_t light_queue = NULL;
/* Servo angles (uint8_t), from servo_task to alarm_task */
static QueueHandle_t angle_queue = NULL;
/* Only the task that has this mutex can use the status */
static SemaphoreHandle_t status_mutex = NULL;

/* Status shared by servo_task, alarm_task and oled_task */
static system_status_t status = {.led_text = "apagado"};

/* Converts an LDR reading to a servo angle */
/**
 * @details Rule of three between LDR_RAW_DARK (0 degrees) and LDR_RAW_BRIGHT (180 degrees).
 * Example with a reading of 2480: (2480 - 400) x 180 / (3500 - 400) = 120 degrees.
 *
 * The product reaches 557820, which needs 32 bits. On the ESP32 an int already has them; the
 * uint32_t makes it explicit. The result is never above 180, so it fits in a uint8_t.
 *
 * @param[in] raw LDR reading, from 0 to 4095.
 * @return Angle from 0 to 180. Readings outside the limits stay at 0 or at 180.
 */
static uint8_t light_to_angle(uint16_t raw)
{
    if (raw <= LDR_RAW_DARK) {
        return 0;
    }

    if (raw >= LDR_RAW_BRIGHT) {
        return BSP_SERVO_ANGLE_MAX_DEG;
    }

    return (uint8_t)(((uint32_t)(raw - LDR_RAW_DARK) * BSP_SERVO_ANGLE_MAX_DEG) / (LDR_RAW_BRIGHT - LDR_RAW_DARK));
}

/* Sets the red and green LEDs and saves the text for the display */
/**
 * @details It always writes both colors, so the previous one never stays on.
 *
 * ESP_ERROR_CHECK(): a task cannot return an error, so if the call fails it prints the error
 * and restarts the board.
 *
 * @param[in] red Brightness of the red LED, from 0 to 255.
 * @param[in] green Brightness of the green LED, from 0 to 255.
 * @param[in] led_text Text shown in the display. Only the pointer is saved, so it must be a
 * string that always exists, such as a literal.
 */
static void set_alarm(uint8_t red, uint8_t green, const char *led_text)
{
    ESP_ERROR_CHECK(bsp_rgb_led_set_channel(BSP_RGB_LED_CHANNEL_RED, red));
    ESP_ERROR_CHECK(bsp_rgb_led_set_channel(BSP_RGB_LED_CHANNEL_GREEN, green));

    (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
    /* Nobody else can use the status between Take and Give */
    status.led_text = led_text;
    (void)xSemaphoreGive(status_mutex);
}

/* Writes the lines in the display; an error is only reported, the system keeps working */
/**
 * @param[in] lines Text of each line; NULL leaves it blank.
 */
static void show_lines(const char *const lines[BSP_DISPLAY_LINE_COUNT])
{
    esp_err_t err = bsp_display_write_lines(lines);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display not responding: %s", esp_err_to_name(err));
    }
}

/* Task: each press of the button changes the system between on and off */
/**
 * @details
 * 1. Sleeps until the button is pressed.
 * 2. Reads the bits. The & keeps only SYSTEM_ON_BIT.
 * 3. If it was on, clears the bit. If it was off, sets it, which also wakes up ldr_task.
 *
 * Reading the bit and changing it later is safe because this is the only task that writes it.
 *
 * @param[in] arg Not used; FreeRTOS requires it.
 */
static void button_task(void *arg)
{
    (void)arg;

    while (true) {
        /* Sleep until there is a press */
        ESP_ERROR_CHECK(bsp_button_wait_press());

        EventBits_t bits = xEventGroupGetBits(system_events);

        /* It was on: turn it off */
        if ((bits & SYSTEM_ON_BIT) != 0) {
            xEventGroupClearBits(system_events, SYSTEM_ON_BIT);
            ESP_LOGI(TAG, "system OFF");
            continue;
        }

        /* It was off: turn it on */
        xEventGroupSetBits(system_events, SYSTEM_ON_BIT);
        ESP_LOGI(TAG, "system ON");
    }
}

/* Task: while the system is on, reads the LDR every 50 ms and sends the reading */
/**
 * @details Arguments of xEventGroupWaitBits():
 * - SYSTEM_ON_BIT: the bit to wait for. If it is already 1, the task does not stop.
 * - pdFALSE: do not clear the bit on exit, because it must stay on for everybody.
 * - pdTRUE: wait for all the bits; with a single one it makes no difference.
 * - portMAX_DELAY: no time limit.
 *
 * xQueueSend() copies the value into the queue, so raw can be a local variable.
 *
 * vTaskDelay() and not vTaskDelayUntil(): after a pause with the system off,
 * vTaskDelayUntil() would try to recover all the missed readings at once.
 *
 * @param[in] arg Not used; FreeRTOS requires it.
 */
static void ldr_task(void *arg)
{
    (void)arg;

    while (true) {
        /* Sleep while the system is off */
        (void)xEventGroupWaitBits(system_events, SYSTEM_ON_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

        /* Read the light and send it to servo_task */
        uint16_t raw = 0;
        ESP_ERROR_CHECK(bsp_adc_read_raw(BSP_ADC_INPUT_LDR, &raw));
        (void)xQueueSend(light_queue, &raw, portMAX_DELAY);

        vTaskDelay(pdMS_TO_TICKS(LDR_PERIOD_MS));
    }
}

/* Task: receives each reading, moves the servo and sends the angle to alarm_task */
/**
 * @details It does not check if the system is on: while it is off no readings arrive, so the
 * task sleeps in xQueueReceive() and the servo stays where it was.
 *
 * The reading and its angle are saved with the mutex, so the display never shows a reading
 * with the angle of another one.
 *
 * @param[in] arg Not used; FreeRTOS requires it.
 */
static void servo_task(void *arg)
{
    (void)arg;

    while (true) {
        /* Sleep until there is a reading */
        uint16_t raw = 0;
        (void)xQueueReceive(light_queue, &raw, portMAX_DELAY);

        /* Move the servo */
        uint8_t angle_deg = light_to_angle(raw);
        ESP_ERROR_CHECK(bsp_servo_set_angle(angle_deg));

        (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
        /* Save the reading and its angle together */
        status.light_raw = raw;
        status.angle_deg = angle_deg;
        (void)xSemaphoreGive(status_mutex);

        /* Tell alarm_task the new position */
        (void)xQueueSend(angle_queue, &angle_deg, portMAX_DELAY);
    }
}

/* Task: red LED at the ends, green LED at the center, off in any other position */
/**
 * @details xQueueReceive() waits 200 ms at most. Without that limit the task would keep
 * sleeping when the system is turned off, and the LED would stay on.
 *
 * The position is the angle sent to the servo: the SG90 does not report where it really is.
 *
 * @param[in] arg Not used; FreeRTOS requires it.
 */
static void alarm_task(void *arg)
{
    (void)arg;

    while (true) {
        uint8_t angle_deg = 0;
        BaseType_t received = xQueueReceive(angle_queue, &angle_deg, pdMS_TO_TICKS(ALARM_TIMEOUT_MS));

        /* No angles: the system is off. angle_deg is not valid here */
        if (received != pdPASS) {
            set_alarm(0, 0, "apagado");
            continue;
        }

        /* One of the ends */
        if ((angle_deg <= ALARM_TOLERANCE_DEG) || (angle_deg >= (BSP_SERVO_ANGLE_MAX_DEG - ALARM_TOLERANCE_DEG))) {
            set_alarm(BSP_RGB_LED_BRIGHTNESS_MAX, 0, "rojo");
            continue;
        }

        /* Center */
        if ((angle_deg >= (ALARM_CENTER_DEG - ALARM_TOLERANCE_DEG))
            && (angle_deg <= (ALARM_CENTER_DEG + ALARM_TOLERANCE_DEG))) {
            set_alarm(0, BSP_RGB_LED_BRIGHTNESS_MAX, "verde");
            continue;
        }

        /* Any other position */
        set_alarm(0, 0, "apagado");
    }
}

/* Task: shows the status of the system about 4 times per second */
/**
 * @details The status is copied while the task has the mutex, and the display is written
 * later with the copy. Writing takes about 35 ms; with the mutex taken, servo_task and
 * alarm_task would have to wait all that time.
 *
 * snprintf() never writes more than the size it receives, so a long text is cut instead of
 * writing out of the array.
 *
 * @param[in] arg Not used; FreeRTOS requires it.
 */
static void oled_task(void *arg)
{
    (void)arg;

    while (true) {
        /* At the beginning, so it also runs after a continue */
        vTaskDelay(pdMS_TO_TICKS(OLED_PERIOD_MS));

        EventBits_t bits = xEventGroupGetBits(system_events);

        /* System off: nothing else to show */
        if ((bits & SYSTEM_ON_BIT) == 0) {
            show_lines(off_lines);
            continue;
        }

        (void)xSemaphoreTake(status_mutex, portMAX_DELAY);
        /* Copy the whole struct */
        system_status_t current = status;
        (void)xSemaphoreGive(status_mutex);

        /* Prepare the text of each line */
        char light_text[OLED_TEXT_SIZE];
        char angle_text[OLED_TEXT_SIZE];
        char led_text[OLED_TEXT_SIZE];
        (void)snprintf(light_text, sizeof(light_text), "Luz:   %u", (unsigned int)current.light_raw);
        (void)snprintf(angle_text, sizeof(angle_text), "Servo: %u grados", (unsigned int)current.angle_deg);
        (void)snprintf(led_text, sizeof(led_text), "LED:   %s", current.led_text);

        const char *lines[BSP_DISPLAY_LINE_COUNT] = {"SISTEMA ON", NULL, light_text, angle_text, led_text};
        show_lines(lines);
    }
}

/* Creates the event group, the queues, the mutex and the five tasks */
/**
 * @details Inputs: none. Outputs: the tasks and the returned error code.
 *
 * The tasks are created at the end because they start running right away and use the other
 * objects.
 *
 * Parameters of xTaskCreate(): function of the task, name (for debugging), stack size in
 * bytes, data it receives (NULL: none), priority and handle (NULL: not needed). It returns
 * pdPASS if there was enough memory.
 */
esp_err_t system_tasks_start(void)
{
    /* Event group: every bit starts at 0, so the system starts off */
    system_events = xEventGroupCreate();

    if (system_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Queues: number of values and size of each one */
    light_queue = xQueueCreate(QUEUE_LENGTH, sizeof(uint16_t));

    if (light_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    angle_queue = xQueueCreate(QUEUE_LENGTH, sizeof(uint8_t));

    if (angle_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Mutex of the status */
    status_mutex = xSemaphoreCreateMutex();

    if (status_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Tasks */
    BaseType_t created = xTaskCreate(button_task, "button", TASK_STACK_BYTES, NULL, BUTTON_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(alarm_task, "alarm", TASK_STACK_BYTES, NULL, ALARM_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(servo_task, "servo", TASK_STACK_BYTES, NULL, SERVO_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(ldr_task, "ldr", TASK_STACK_BYTES, NULL, LDR_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    created = xTaskCreate(oled_task, "oled", TASK_STACK_BYTES, NULL, OLED_TASK_PRIORITY, NULL);

    if (created != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}
