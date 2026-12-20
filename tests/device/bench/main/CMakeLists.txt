set(gfx ${CMAKE_CURRENT_LIST_DIR}/../../../../components/gfx/src)
idf_component_register(SRCS "main.c" "twins.c" "device.c" PRIV_INCLUDE_DIRS ${gfx} PRIV_REQUIRES gfx ui)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
