cmake_minimum_required(VERSION 3.22)

option(SUMIOS_VPN "Experimental Tailscale client" OFF)
if(SUMIOS_VPN)
    set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/build/vpn-deps")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;components/vpn/sdkconfig.defaults")
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()

option(SUMIOS_USB_PORTAL "Experimental local USB Ethernet for the Portal" OFF)
option(SUMIOS_USB_HID "USB keyboard and mouse for the foreground Keyboard app" OFF)
if(SUMIOS_USB_HID)
    if(SUMIOS_USB_PORTAL)
        message(FATAL_ERROR "Choose a single USB device mode")
    endif()
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "components/system/hid.defaults")
    include(components/portal_usb/deps.cmake)
endif()
if(SUMIOS_USB_PORTAL)
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "components/portal_usb/sdkconfig.defaults")
    include(components/portal_usb/deps.cmake)
endif()

include(components/system/ssh.cmake)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Only what main needs, so nothing unused is even compiled.
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(SUMIOS_VPN "${SUMIOS_VPN}")

idf_build_set_property(SUMIOS_USB_PORTAL "${SUMIOS_USB_PORTAL}")
idf_build_set_property(SUMIOS_USB_HID "${SUMIOS_USB_HID}")

project(sumios)

# ESP-IDF maps the project and IDF roots for __FILE__. These two components
# are extracted below the build directory, which can be outside either root.
if(CONFIG_APP_REPRODUCIBLE_BUILD)
    foreach(dep IN ITEMS libssh sock_utils)
        idf_component_get_property(dep_lib ${dep} COMPONENT_LIB)
        idf_component_get_property(dep_dir ${dep} COMPONENT_DIR)
        target_compile_options(${dep_lib} PRIVATE "-fmacro-prefix-map=${dep_dir}=./direct-deps/${dep}")
    endforeach()
endif()
