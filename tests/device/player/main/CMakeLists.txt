# Three files of tests/data/mp3 for the decoder, and the card's select pin to take the card away.
set(mp3 ${CMAKE_CURRENT_LIST_DIR}/../../../data/mp3)
idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES app_update audio board esp_driver_gpio esp_partition esp_timer esp_wifi gfx heap nvs_flash
        radio system
    EMBED_FILES ${mp3}/cbr128.mp3 ${mp3}/s320.mp3 ${mp3}/vbr48.mp3)
# run.py streams builds with -DPLAYER_STREAMS=1.
if(PLAYER_STREAMS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STREAMS=1)
endif()
