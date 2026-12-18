idf_component_register(SRCS "main.c"
    PRIV_REQUIRES board esp_driver_usb_serial_jtag esp_timer heap mbedtls system update vfs)
