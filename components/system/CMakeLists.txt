idf_build_get_property(usb_portal SUMIOS_USB_PORTAL)
idf_build_get_property(usb_hid SUMIOS_USB_HID)
if(usb_hid)
    set(hid_libs tinyusb esp_tinyusb)
endif()
if(usb_portal)
    set(usb_offers ${CMAKE_CURRENT_BINARY_DIR}/usb_store.c)
endif()

idf_component_register(
    SRCS "src/app_ram.c" "src/apps.c" "src/awake.c" "src/catalog.c" "src/files.c" "src/keymap.c" "src/library.c"
         "src/link.c" "src/listing.c" "src/play.c" "src/run.c" "src/screen.c" "src/services.c" "src/fonts.c" "src/city_api.c"
         "src/settings.c" "src/slots.c" "src/sound.c" "src/store.c" "src/store_card.c" "src/web_store.c" "src/table.c" "src/tilt.c"
         "src/update.c" "src/values.c" "src/forecast.c" "src/weather.c"
         "src/vpn.c" "src/chat.c" "src/chat_wire.c" "src/connect.c" "src/app_http.c" "src/direct/direct.c" "src/direct/card.c"
         "src/direct/network.c" "src/direct/ssh.c" "src/direct/api.c"
         "src/direct/mail.c" "src/direct/feeds.c" "src/direct/ftp.c"
         "src/devices.c" "src/vault.c"
         "src/album.c" "src/album_fetch.c" "src/album_jpeg.c" ${usb_offers}
    INCLUDE_DIRS "include" "../../sdk"
    REQUIRES board shell
    # espcoredump is not called from here. Without a component that needs it there is no crash log.
    PRIV_REQUIRES sock_utils libssh esp_http_client app_update audio esp-tls esp_app_format esp_mm esp_partition esp_timer
                  espcoredump fatfs gfx heap lwip mbedtls nvs_flash player portal radio ui update vpn
                  esp_driver_rmt ${hid_libs})
if(usb_hid)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE SUMIOS_USB_HID=1)
endif()

idf_build_get_property(python PYTHON)
set(root ${CMAKE_CURRENT_LIST_DIR}/../..)
set(summaries ${CMAKE_CURRENT_BINARY_DIR}/store_summaries.h)
add_custom_command(
    OUTPUT ${summaries}
    COMMAND ${python} ${root}/tools/portal/pack.py --summaries ${summaries}
    DEPENDS ${root}/tools/portal/pack.py ${root}/components/portal/text/pl.json
            ${root}/components/portal/text/en.json
    VERBATIM)
target_sources(${COMPONENT_LIB} PRIVATE ${summaries})
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

if(usb_portal)
    add_custom_command(
        OUTPUT ${usb_offers}
        COMMAND ${python} ${root}/tools/apps/usb_store.py ${usb_offers}
        DEPENDS ${root}/tools/apps/usb_store.py ${root}/sumios.json ${root}/sdk/include/sumios/app.h
        COMMENT "Pinning official USB Store offers"
        VERBATIM)
endif()

idf_build_get_property(SUMIOS_VPN SUMIOS_VPN)
if(SUMIOS_VPN)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE SUMIOS_VPN=1)
endif()

# The Wi-Fi library has a function called os_random too. Apps keep the name, since they find the
# system's functions by number.
target_compile_definitions(${COMPONENT_LIB} PRIVATE os_random=system_random)

# A public key of the device tests, as "0x04,0x..,...". Only they build with it, and
# tools/release/pack.py refuses such a build.
if(SUMIOS_TEST_KEY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "SUMIOS_TEST_KEY=${SUMIOS_TEST_KEY}")
endif()

# No list of updates that expired before this system was made is believed, whatever the clock says.
# The time of the last commit, in UTC seconds, so that the same sources give the same files.
# Without git: the time of the build, or SOURCE_DATE_EPOCH when that is set.
execute_process(COMMAND git -c safe.directory=* log -1 --format=%ct
                WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR} OUTPUT_VARIABLE built
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT built MATCHES "^[0-9]+$")
    string(TIMESTAMP built "%s" UTC)
endif()
set_source_files_properties(src/update.c PROPERTIES COMPILE_DEFINITIONS "SUMIOS_BUILT=${built}")
