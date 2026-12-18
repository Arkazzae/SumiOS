set(deps app_update audio board esp_driver_gpio esp_partition esp_timer esp_wifi gfx heap nvs_flash
         player radio system)
if(PLAYER_MEMORY)
    # Separate image with a file in RAM, offline Wi-Fi and a silent sink. No card or flash writes.
    idf_component_register(SRCS "memory.c" PRIV_REQUIRES ${deps})
    foreach(name files_play_open files_play_read files_play_seek files_play_close wifi_hold
            wifi_release wifi_facts radio_room audio_start heap_caps_malloc)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${name}")
    endforeach()
    return()
endif()

# Three files of tests/data/mp3 for the decoder, and the card's select pin to take the card away.
# stages.c builds the decoder's sources once more, at -O2 like the audio component.
set(mp3 ${CMAKE_CURRENT_LIST_DIR}/../../../data/mp3)
idf_component_register(
    SRCS "main.c" "stages.c"
    INCLUDE_DIRS "../../../../components/audio/src"
    PRIV_REQUIRES ${deps}
    EMBED_FILES ${mp3}/cbr128.mp3 ${mp3}/s320.mp3 ${mp3}/vbr48.mp3)
set_source_files_properties(stages.c PROPERTIES COMPILE_OPTIONS "-O2")
# run.py streams builds with -DPLAYER_STREAMS=1.
if(PLAYER_STREAMS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE STREAMS=1)
endif()
