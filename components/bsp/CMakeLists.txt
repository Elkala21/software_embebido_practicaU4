idf_component_register(SRCS "src/bsp.c"
                            "src/bsp_adc.c"
                            "src/bsp_button.c"
                            "src/bsp_display.c"
                            "src/bsp_rgb_led.c"
                            "src/bsp_servo.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       PRIV_REQUIRES esp_adc
                                     esp_driver_gpio
                                     esp_driver_i2c
                                     esp_driver_ledc
                                     esp_driver_mcpwm
                                     u8g2)
