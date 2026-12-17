cmake_minimum_required(VERSION 3.22)

# Times the drawing code on the device. run.py builds and starts it.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components/gfx ${root}/components/ui)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER bench)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(bench)
