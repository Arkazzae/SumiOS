idf_component_register(
    SRCS "src/battery.c" "src/button.c" "src/i2c.c" "src/keyboard.c" "src/panel.c" "src/sweep.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_adc esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_spi esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
