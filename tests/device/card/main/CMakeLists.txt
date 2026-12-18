idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES board esp_driver_sdspi esp_rom esp_timer fatfs heap sdmmc)
