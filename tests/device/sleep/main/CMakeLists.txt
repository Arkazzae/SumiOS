idf_component_register(SRCS "main.c"
    PRIV_REQUIRES app_update board esp_driver_usb_serial_jtag esp_mm esp_partition esp_timer system
                  vfs)

# The system finds the app where this test mapped it, reads the settings with the screen off after
# 30 s and saves none, and this test logs the backlight and the keys the app gets.
foreach(name apps_catalog apps_map apps_unmap apps_mapped settings_load settings_save panel_backlight
             run_key)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${name}")
endforeach()
