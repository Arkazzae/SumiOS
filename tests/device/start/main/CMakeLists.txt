# The system's own main.c, and the wrappers that time each step it takes. The linker sends every
# call of these functions from another file to __wrap_<name>, which calls __real_<name>.
set(steps app_main slots_start apps_start screen_start panel_start panel_window panel_send)
# Nothing in the image may write to flash: these go to wrappers that refuse.
set(writes esp_partition_write esp_partition_write_raw esp_partition_erase_range)
idf_component_register(
    SRCS "start.c" "${CMAKE_CURRENT_LIST_DIR}/../../../../main/main.c"
    PRIV_REQUIRES board esp_app_format esp_hw_support esp_partition esp_system esp_timer gfx
                  system)
foreach(step ${steps} ${writes})
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${step}")
endforeach()
# run.py builds with -DSTART_PAD_KB=<n> to make the image larger by n KB of unused constants.
if(START_PAD_KB)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PAD_KB=${START_PAD_KB})
endif()
