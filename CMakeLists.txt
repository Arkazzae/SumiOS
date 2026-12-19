cmake_minimum_required(VERSION 3.22)

option(SUMIOS_VPN "Experimental Tailscale client" OFF)
if(SUMIOS_VPN)
    set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/build/vpn-deps")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;components/vpn/sdkconfig.defaults")
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()

option(SUMIOS_USB_PORTAL "Experimental local USB Ethernet for the Portal" OFF)
if(SUMIOS_USB_PORTAL)
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "components/portal_usb/sdkconfig.defaults")
    include(components/portal_usb/deps.cmake)
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Only what main needs, so nothing unused is even compiled.
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(SUMIOS_VPN "${SUMIOS_VPN}")

idf_build_set_property(SUMIOS_USB_PORTAL "${SUMIOS_USB_PORTAL}")

project(sumios)
