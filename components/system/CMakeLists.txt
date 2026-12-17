idf_component_register(
    SRCS "src/apps.c" "src/catalog.c" "src/files.c" "src/keymap.c" "src/run.c" "src/screen.c"
         "src/services.c" "src/settings.c" "src/slots.c" "src/table.c" "src/tilt.c" "src/tone.c"
         "src/values.c"
    INCLUDE_DIRS "include" "../../sdk"
    REQUIRES board shell
    # espcoredump is not called from here. Without a component that needs it there is no crash log.
    PRIV_REQUIRES app_update esp_app_format esp_mm esp_partition esp_timer espcoredump fatfs gfx
                  heap nvs_flash ui)
