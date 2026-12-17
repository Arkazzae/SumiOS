file(GLOB sources src/*.c)
idf_component_register(SRCS ${sources} INCLUDE_DIRS "include" REQUIRES gfx)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
