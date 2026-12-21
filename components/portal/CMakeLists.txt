# The pure parts in src/, tested on a computer, and the server and the mDNS responder's task on the
# device in device/ and src/mdns_device.c. The web
# front is packed into a C table at build time, in the build folder, so no generated file is kept
# in the repository.
set(web_table ${CMAKE_CURRENT_BINARY_DIR}/portal_web.c)

idf_build_get_property(usb_portal SUMIOS_USB_PORTAL)
if(usb_portal)
    set(usb_transport portal_usb)
endif()

idf_component_register(
    SRCS "src/auth.c" "src/extension.c" "src/json.c" "src/name.c" "src/path.c" "src/request.c" "src/store.c"
         "src/screen.c" "src/mdns.c" "src/mdns_device.c"
         "device/card.c" "device/live.c" "device/portal.c" "device/server.c" ${web_table}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "../../sdk/include"
    PRIV_REQUIRES update esp_https_server esp_http_server esp_netif esp_timer fatfs lwip mbedtls nvs_flash radio
                  ${usb_transport})

if(usb_portal)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC SUMIOS_USB_PORTAL=1)
endif()

# A file added to web/ shows on the next configure, a change to one at once.
file(GLOB_RECURSE web_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/web/*)
# The windows the firmware carries come from the apps, made by tools/apps/portal.py.
file(GLOB window_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../../apps/*/app.json
     ${CMAKE_CURRENT_LIST_DIR}/../../apps/*/portal/*)
idf_build_get_property(python PYTHON)
add_custom_command(
    OUTPUT ${web_table}
    COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/../../tools/portal/pack.py ${web_table}
    DEPENDS ${web_files} ${window_files} ${CMAKE_CURRENT_LIST_DIR}/../../tools/portal/pack.py
            ${CMAKE_CURRENT_LIST_DIR}/extensions.json ${CMAKE_CURRENT_LIST_DIR}/../../tools/apps/portal.py
            ${CMAKE_CURRENT_LIST_DIR}/../../sdk/portal/sumi.js
            ${CMAKE_CURRENT_LIST_DIR}/text/pl.json ${CMAKE_CURRENT_LIST_DIR}/text/en.json
    COMMENT "Packing the portal's web front"
    VERBATIM)

# The encoder and the hashes run inside the screen's sending, for every group, so they are built
# for speed like the components that draw.
set_source_files_properties(src/screen.c device/live.c PROPERTIES COMPILE_OPTIONS "-O2")
