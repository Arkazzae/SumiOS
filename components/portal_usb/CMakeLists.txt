idf_build_get_property(usb_portal SUMIOS_USB_PORTAL)
if(NOT usb_portal)
    idf_component_register()
    return()
endif()

idf_component_register(SRCS "network.c" "ncm.c" INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_tinyusb tinyusb esp_netif lwip esp_hw_support esp_hal_usb)
idf_component_get_property(tusb_dir esp_tinyusb COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${tusb_dir}/include_private")
