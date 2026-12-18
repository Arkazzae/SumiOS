idf_component_register(SRCS "main.c"
    PRIV_REQUIRES board esp_driver_usb_serial_jtag esp_partition esp_timer nvs_flash radio system)

# Guards, so that the test cannot join a network, make a sound or write the owner's flash, and apps
# open as on a new device. main.c says what each one does.
set(wrapped radio_start audio_volume os_load settings_load settings_save nvs_open_from_partition
    nvs_flash_erase_partition esp_partition_write esp_partition_write_raw esp_partition_erase_range)

# Built against a tree without the portal, the test leaves out its commands. The portal itself comes
# in through the system, so only its header is needed here.
if(EXISTS ${root}/components/portal)
    target_include_directories(${COMPONENT_LIB} PRIVATE ${root}/components/portal/include)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PORTAL=1)
    list(APPEND wrapped http_stop)
endif()

foreach(name ${wrapped})
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${name}")
endforeach()
