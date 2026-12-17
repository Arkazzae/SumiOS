cmake_minimum_required(VERSION 3.22)

# Measures what Wi-Fi and Bluetooth cost in memory and time. run.py builds and starts it.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components/system)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER radio)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(radio)
