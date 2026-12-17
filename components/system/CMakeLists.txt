idf_component_register(
    SRCS "src/apps.c" "src/catalog.c" "src/files.c" "src/keymap.c" "src/link.c" "src/play.c"
         "src/run.c" "src/screen.c" "src/services.c" "src/settings.c" "src/slots.c" "src/sound.c"
         "src/table.c" "src/tilt.c" "src/values.c"
    INCLUDE_DIRS "include" "../../sdk"
    REQUIRES board shell
    # espcoredump is not called from here. Without a component that needs it there is no crash log.
    PRIV_REQUIRES app_update audio esp-tls esp_app_format esp_mm esp_partition esp_timer
                  espcoredump fatfs gfx heap lwip mbedtls nvs_flash player radio ui)

# The Wi-Fi library has a function called os_random too. Apps keep the name, since they find the
# system's functions by number.
target_compile_definitions(${COMPONENT_LIB} PRIVATE os_random=system_random)
