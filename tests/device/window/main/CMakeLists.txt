idf_component_register(
    SRCS "main.c" "../app/work.c"
    INCLUDE_DIRS "../app"
    PRIV_REQUIRES system esp_partition spi_flash esp_mm heap espcoredump esp_timer)

# The test app in two builds, each linked for the app windows, checked and embedded here.
set(app ${CMAKE_CURRENT_LIST_DIR}/../app)
idf_build_get_property(python PYTHON)
foreach(variant A B)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/app_${variant})
    add_custom_command(OUTPUT ${out}.bin
        COMMAND ${python} -B ${app}/build.py ${variant} ${out} --cc ${CMAKE_C_COMPILER}
        DEPENDS ${app}/app.c ${app}/app.h ${app}/work.c ${app}/work.h ${app}/app.ld
            ${app}/check.py ${app}/build.py ${app}/../../../../tools/xtensa_elf.py
            ${app}/../../../../tools/apps/rom.py
        VERBATIM)
    add_custom_target(app_${variant} DEPENDS ${out}.bin)
    target_add_binary_data(${COMPONENT_LIB} ${out}.bin BINARY DEPENDS app_${variant})
endforeach()
