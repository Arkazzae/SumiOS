cmake_minimum_required(VERSION 3.22)

# Joins the network that the owner types on the device, and measures connecting, the time, a download
# and 50 times off and on. join.py builds and starts it.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components/radio ${root}/components/board ${root}/components/gfx)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER join)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(join)
