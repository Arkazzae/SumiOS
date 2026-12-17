idf_component_register(
    SRCS "main.c" "../app/work.c"
    INCLUDE_DIRS "../app"
    PRIV_REQUIRES system esp_partition spi_flash esp_mm heap espcoredump esp_timer)

# The test app in two builds, each linked for the app windows, checked and embedded here.
set(app ${CMAKE_CURRENT_LIST_DIR}/../app)
idf_build_get_property(idf_path IDF_PATH)
idf_build_get_property(python PYTHON)
set(rom ${idf_path}/components/esp_rom/esp32s3/ld)
foreach(variant A B)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/app_${variant})
    add_custom_command(OUTPUT ${out}.bin
        # Code generation as for the system's own code, so that the timings compare.
        COMMAND ${CMAKE_C_COMPILER} -std=gnu17 -Os -freorder-blocks -mno-target-align -g
            -mlongcalls -ffunction-sections -fdata-sections -fno-jump-tables
            -fno-tree-switch-conversion -fstrict-volatile-bitfields -fno-common -ffreestanding
            -nostdlib -Wall -Wextra -Werror
            -DVARIANT='${variant}' -I${app} ${app}/app.c ${app}/work.c
            -T ${app}/app.ld -T ${rom}/esp32s3.rom.libgcc.ld -T ${rom}/esp32s3.rom.libc.ld
            -Wl,--emit-relocs -Wl,--gc-sections -Wl,-Map=${out}.map -o ${out}.elf
        COMMAND ${CMAKE_OBJCOPY} -O binary ${out}.elf ${out}.raw
        COMMAND ${python} ${app}/check.py ${out}.elf ${out}.raw ${out}.bin
        DEPENDS ${app}/app.c ${app}/app.h ${app}/work.c ${app}/work.h ${app}/app.ld
            ${app}/check.py
        VERBATIM)
    add_custom_target(app_${variant} DEPENDS ${out}.bin)
    target_add_binary_data(${COMPONENT_LIB} ${out}.bin BINARY DEPENDS app_${variant})
endforeach()
