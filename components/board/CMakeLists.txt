idf_component_register(
    SRCS "src/audio.c" "src/battery.c" "src/bmi270.c" "src/bmi270_config.c" "src/button.c" "src/card.c" "src/i2c.c"
        "src/keyboard.c" "src/motion.c" "src/panel.c" "src/sweep.c"
    INCLUDE_DIRS "include"
    REQUIRES sdmmc
    PRIV_REQUIRES esp_adc esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_ledc
        esp_driver_sdspi esp_driver_spi esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
