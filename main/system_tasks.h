/**
 * @file system_tasks.h
 * @brief Tasks of the system: button, LDR, servo, alarm and display.
 */
#ifndef SYSTEM_TASKS_H
#define SYSTEM_TASKS_H

#include "esp_err.h"

/* Creates the tasks; the system starts off */
/**
 * @brief Creates the five tasks and what they use to communicate. Call it only once, after
 * bsp_init().
 *
 * @return ESP_OK if everything was created, or ESP_ERR_NO_MEM if there was not enough memory.
 */
esp_err_t system_tasks_start(void);

#endif /* SYSTEM_TASKS_H */
