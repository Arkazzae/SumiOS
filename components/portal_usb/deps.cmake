# Use the two pinned registry packages only for the optional build. Keep their
# manifests and the dependency manager's lock file out of the firmware tree.
set(SUMIOS_USB_DEPS "${CMAKE_CURRENT_LIST_DIR}/../../build/usb-deps/managed_components"
    CACHE PATH "Managed components from tools/portal_usb/prepare.py")
set(ENV{IDF_COMPONENT_MANAGER} 0)
function(usb_dependency name hash)
    set(source "${SUMIOS_USB_DEPS}/espressif__${name}")
    if(NOT EXISTS "${source}/.component_hash")
        message(FATAL_ERROR "Run python tools/portal_usb/prepare.py with ESP-IDF active")
    endif()
    file(READ "${source}/.component_hash" installed)
    if(NOT installed STREQUAL hash)
        message(FATAL_ERROR "Unexpected ${name} version in ${source}")
    endif()
    set(link "${CMAKE_BINARY_DIR}/usb-components/${name}")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/usb-components")
    file(CREATE_LINK "${source}" "${link}" SYMBOLIC)
    list(APPEND EXTRA_COMPONENT_DIRS "${link}")
    set(EXTRA_COMPONENT_DIRS "${EXTRA_COMPONENT_DIRS}" PARENT_SCOPE)
endfunction()

usb_dependency(esp_tinyusb cfb066b239957ebfba5f7a7764e534b3000d3b400fd42d11bedb6ee5e6eaf3c9)
usb_dependency(tinyusb 95e10bf67a64897daadb95681c032cfbbdc77240931fc23f47709a254a3db290)
