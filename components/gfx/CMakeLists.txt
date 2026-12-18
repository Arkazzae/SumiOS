file(GLOB sources src/*.c assets/*.c)
idf_component_register(SRCS ${sources} "src/fill_s3.S" "src/dim_s3.S" "src/transpose_s3.S" "src/white_s3.S"
                       INCLUDE_DIRS "include")
# The SDK is built for size. Everything here runs for every pixel.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
