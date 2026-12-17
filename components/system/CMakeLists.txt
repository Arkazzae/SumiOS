idf_component_register(
    SRCS "src/keymap.c" "src/later.c" "src/screen.c" "src/settings.c" "src/slots.c"
    INCLUDE_DIRS "include"
    REQUIRES board shell
    # espcoredump is not called from here. Without a component that needs it there is no crash log.
    PRIV_REQUIRES app_update esp_app_format esp_timer espcoredump gfx nvs_flash ui)
