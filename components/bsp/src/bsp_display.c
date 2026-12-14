/**
 * @file bsp_display.c
 * @brief Driver of the SSD1306 OLED display, based on the u8g2 library and the I2C driver.
 *
 * @details u8g2 draws the text in RAM and knows the commands of the display, but it does not
 * know the ESP32. It asks for what it needs through two callbacks written here: one sends
 * bytes over I2C and the other one waits.
 */
#include "bsp_display.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "bsp_config.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "u8g2.h"

/* u8g2 sends at most 32 bytes per I2C transfer */
#define DISPLAY_TRANSFER_MAX_SIZE   32
/* Font of 6x10 pixels: 128 / 6 = 21 columns and 6 rows */
#define DISPLAY_FONT                u8g2_font_6x10_tf
/* Distance between two lines */
#define DISPLAY_LINE_HEIGHT_PX      10
/* u8g2 places the text by its baseline: 8 px leave room for the letters of the first row */
#define DISPLAY_FIRST_BASELINE_PX   8
/* Values that the u8g2 callbacks return */
#define DISPLAY_CALLBACK_OK         1
#define DISPLAY_CALLBACK_ERROR      0

/* Becomes true once the display has been configured */
static bool initialized = false;

/* The display as a device of the I2C bus */
static i2c_master_dev_handle_t device = NULL;

/* Data of u8g2: model of the display, font and position of the image in RAM */
static u8g2_t u8g2;

/* Bytes of the transfer that u8g2 is preparing; they are sent together when it ends */
static uint8_t transfer[DISPLAY_TRANSFER_MAX_SIZE];
static size_t transfer_length = 0;

/* First error of the current screen: the callbacks cannot return an esp_err_t */
static esp_err_t frame_err = ESP_OK;

/* Saves an error, only if it is the first one of this screen */
static void record_error(esp_err_t err)
{
    if (frame_err == ESP_OK) {
        frame_err = err;
    }
}

/* Adds bytes to the transfer */
/**
 * @param[in] data Bytes to add.
 * @param[in] length Number of bytes.
 * @return DISPLAY_CALLBACK_OK, or DISPLAY_CALLBACK_ERROR if they do not fit.
 */
static uint8_t append_bytes(const uint8_t *data, size_t length)
{
    if (length > (sizeof(transfer) - transfer_length)) {
        record_error(ESP_ERR_INVALID_SIZE);
        return DISPLAY_CALLBACK_ERROR;
    }

    memcpy(&transfer[transfer_length], data, length);
    transfer_length = transfer_length + length;

    return DISPLAY_CALLBACK_OK;
}

/* Sends the transfer over I2C */
/**
 * @return DISPLAY_CALLBACK_OK, or DISPLAY_CALLBACK_ERROR if the display does not answer.
 */
static uint8_t send_transfer(void)
{
    esp_err_t err = i2c_master_transmit(device, transfer, transfer_length, BSP_DISPLAY_I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        record_error(err);
        return DISPLAY_CALLBACK_ERROR;
    }

    return DISPLAY_CALLBACK_OK;
}

/* Callback: u8g2 calls it to send bytes to the display */
/**
 * @details Messages used: START_TRANSFER empties the buffer, SEND adds bytes to it and
 * END_TRANSFER sends it. INIT and SET_DC need nothing with I2C.
 *
 * @param[in] u8x8 Not used; u8g2 requires it.
 * @param[in] msg What u8g2 is asking for.
 * @param[in] arg_int Number of bytes, in SEND.
 * @param[in] arg_ptr The bytes, in SEND.
 * @return DISPLAY_CALLBACK_OK or DISPLAY_CALLBACK_ERROR.
 */
static uint8_t byte_callback(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    (void)u8x8;

    switch (msg) {
    case U8X8_MSG_BYTE_INIT:
    case U8X8_MSG_BYTE_SET_DC:
        return DISPLAY_CALLBACK_OK;
    case U8X8_MSG_BYTE_START_TRANSFER:
        transfer_length = 0;
        return DISPLAY_CALLBACK_OK;
    case U8X8_MSG_BYTE_SEND:
        return append_bytes(arg_ptr, arg_int);
    case U8X8_MSG_BYTE_END_TRANSFER:
        return send_transfer();
    default:
        return DISPLAY_CALLBACK_ERROR;
    }
}

/* Callback: u8g2 calls it to wait; I2C does not need to move other pins */
/**
 * @param[in] u8x8 Not used; u8g2 requires it.
 * @param[in] msg What u8g2 is asking for; only the delay in ms is needed.
 * @param[in] arg_int Time to wait in ms.
 * @param[in] arg_ptr Not used; u8g2 requires it.
 * @return DISPLAY_CALLBACK_OK.
 */
static uint8_t gpio_and_delay_callback(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    (void)u8x8;
    (void)arg_ptr;

    if (msg == U8X8_MSG_DELAY_MILLI) {
        vTaskDelay(pdMS_TO_TICKS(arg_int));
    }

    return DISPLAY_CALLBACK_OK;
}

/* Creates the I2C bus and adds the display to it */
/**
 * @details I2C uses two wires, SDA (data) and SCL (clock), shared by all the devices of the
 * bus. Each device has an address; the one of the display is 0x3C.
 *
 * enable_internal_pullup is only a backup: the display modules have their own resistors.
 *
 * @return ESP_OK or the I2C error code.
 */
static esp_err_t bus_configuration(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port                       = BSP_DISPLAY_I2C_PORT,
        .sda_io_num                     = BSP_DISPLAY_SDA_GPIO,
        .scl_io_num                     = BSP_DISPLAY_SCL_GPIO,
        .clk_source                     = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt              = BSP_DISPLAY_I2C_GLITCH_FILTER,
        .flags.enable_internal_pullup   = true,
    };
    i2c_master_bus_handle_t bus = NULL;

    /* Create the bus */
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err != ESP_OK) {
        return err;
    }

    /* Add the display */
    i2c_device_config_t device_cfg = {
        .dev_addr_length    = I2C_ADDR_BIT_LEN_7,
        .device_address     = BSP_DISPLAY_I2C_ADDRESS,
        .scl_speed_hz       = BSP_DISPLAY_I2C_FREQ_HZ,
    };

    return i2c_master_bus_add_device(bus, &device_cfg, &device);
}

/* Configures the bus and turns the display on, only the first time */
/**
 * @details Inputs: none. Output: the returned error code.
 *
 * The _f of the u8g2 setup function means full buffer: the whole screen is drawn in RAM
 * (1024 bytes) and then sent at once.
 *
 * The memory of the display has random values when it receives power. That is why an empty
 * image is sent before turning the display on with SetPowerSave(0); otherwise it shows noise
 * until the first text.
 */
esp_err_t bsp_display_init(void)
{
    /* Already configured: nothing to do */
    if (initialized == true) {
        return ESP_OK;
    }

    /* I2C bus */
    esp_err_t err = bus_configuration();
    if (err != ESP_OK) {
        return err;
    }

    /* Display model, rotation (R0 = none) and callbacks */
    u8g2_Setup_ssd1306_i2c_128x64_noname_f(&u8g2, U8G2_R0, byte_callback, gpio_and_delay_callback);
    u8g2_InitDisplay(&u8g2);

    /* Erase the random content and only then turn the display on */
    u8g2_ClearBuffer(&u8g2);
    u8g2_SendBuffer(&u8g2);
    u8g2_SetPowerSave(&u8g2, 0);
    u8g2_SetFont(&u8g2, DISPLAY_FONT);

    initialized = true;

    return ESP_OK;
}

/* Draws the lines in RAM and sends the screen */
/**
 * @details Input: lines. Outputs: the screen and the returned error code.
 *
 * 1. Checks that the driver is initialized and that lines is valid.
 * 2. Clears the image in RAM and draws each line 10 px below the previous one.
 * 3. Sends the image. Any I2C error is saved in frame_err by the callbacks.
 */
esp_err_t bsp_display_write_lines(const char *const lines[BSP_DISPLAY_LINE_COUNT])
{
    /* bsp_display_init() must be called first */
    if (initialized == false) {
        return ESP_ERR_INVALID_STATE;
    }

    /* There must be text to read */
    if (lines == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Start a new screen */
    frame_err = ESP_OK;
    u8g2_ClearBuffer(&u8g2);

    for (size_t line = 0; line < BSP_DISPLAY_LINE_COUNT; line++) {
        /* Blank line */
        if (lines[line] == NULL) {
            continue;
        }

        /* 58 px at most, so it fits in the coordinate type of u8g2 */
        u8g2_uint_t baseline_px = (u8g2_uint_t)(DISPLAY_FIRST_BASELINE_PX + (line * DISPLAY_LINE_HEIGHT_PX));
        u8g2_DrawStr(&u8g2, 0, baseline_px, lines[line]);
    }

    /* Send it */
    u8g2_SendBuffer(&u8g2);

    return frame_err;
}
