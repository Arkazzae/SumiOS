file(GLOB sources src/*.c)
idf_component_register(SRCS ${sources} INCLUDE_DIRS "include" "../../sdk/include")
# The SDK is built for size. The resampler and the mixer run for every sample.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
