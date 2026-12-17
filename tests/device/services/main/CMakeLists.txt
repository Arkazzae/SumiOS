# The board's private bus header, to read the sound chip and the sensor back.
idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "../../../../components/board/src"
    PRIV_REQUIRES board system esp_driver_gpio esp_driver_i2c esp_driver_i2s fatfs
        esp_timer heap)
