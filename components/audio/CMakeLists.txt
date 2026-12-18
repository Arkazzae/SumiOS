file(GLOB sources src/*.c)
idf_component_register(SRCS ${sources} INCLUDE_DIRS "include")
# The SDK is built for size. Everything here runs for every sample.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2>)
# GCC's first scheduling pass moves the loads of straight code to its top, where they run out of
# registers and wait on the stack. Without it the DCT runs half the instructions and the window a
# fifth fewer.
set_source_files_properties(src/mp3_filter.c PROPERTIES COMPILE_OPTIONS -fno-schedule-insns)
