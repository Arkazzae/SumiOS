cmake_minimum_required(VERSION 3.22)

# What Wi-Fi and Bluetooth cost in memory and time. run.py builds and starts it, once with the radios
# and once without them (-DBARE=1), to see what linking them costs.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components/radio)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER radio)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(radio)
