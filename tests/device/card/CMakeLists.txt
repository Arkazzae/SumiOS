cmake_minimum_required(VERSION 3.22)

# Raw reads from the microSD card, in calls of different sizes. run.py builds and starts it.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER card)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(card)
