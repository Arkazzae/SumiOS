idf_component_register(SRCS "main.c" PRIV_REQUIRES esp_hw_support)
target_link_libraries(${COMPONENT_LIB} PRIVATE "${CMAKE_BINARY_DIR}/../probe.o"
                      "${CMAKE_BINARY_DIR}/../fill.o" "${CMAKE_BINARY_DIR}/../copy.o")
