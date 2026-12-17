# The key map is pure, so it is built here without the rest of the system.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../../../..)
idf_component_register(
    SRCS "main.c" "${root}/components/system/src/keymap.c"
    INCLUDE_DIRS "${root}/components/system/include" "${root}/sdk/include"
    PRIV_REQUIRES board esp_event esp_timer esp_wifi gfx heap radio)
