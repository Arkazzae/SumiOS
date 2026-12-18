set(gfx ${CMAKE_CURRENT_LIST_DIR}/../../../../components/gfx)
set(player ${CMAKE_CURRENT_LIST_DIR}/../../../../components/player)
idf_component_register(SRCS "main.c" "original.c" "${gfx}/src/surface.c" "${gfx}/src/fill_s3.S" "${player}/src/resample.c"
                       PRIV_INCLUDE_DIRS ${gfx}/include ${gfx}/src ${player}/include ${player}/src)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
