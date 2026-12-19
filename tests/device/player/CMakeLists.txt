cmake_minimum_required(VERSION 3.22)

# The player on the device, silent: decoding, late buffers, memory, stacks and times. run.py builds
# and starts it.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components)
if(PLAYER_MEMORY)
    set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.memory")
else()
    set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
endif()
set(PROJECT_VER player)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(player)
