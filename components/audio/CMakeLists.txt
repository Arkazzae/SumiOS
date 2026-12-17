file(GLOB sources src/*.c)
idf_component_register(SRCS ${sources} INCLUDE_DIRS "include")
# The SDK is built for size. Everything here runs for every sample.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
