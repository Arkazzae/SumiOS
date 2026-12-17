idf_component_register(
    SRCS "src/slots.c"
    INCLUDE_DIRS "include"
    # espcoredump is not called from here. Without a component that needs it there is no crash log.
    PRIV_REQUIRES app_update esp_app_format esp_timer espcoredump)
