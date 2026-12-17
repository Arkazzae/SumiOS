idf_component_register(SRCS "main.c"
    PRIV_REQUIRES board esp_driver_usb_serial_jtag esp_hw_support gfx nvs_flash system vfs)
target_add_binary_data(${COMPONENT_LIB} ${BUNDLE} BINARY)
