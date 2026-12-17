cmake_minimum_required(VERSION 3.22)

# An update that behaves in the way named by BEHAVIOUR. run.py builds and tries all of them.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components/system)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER trial-${BEHAVIOUR})

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(COMPILE_DEFINITIONS "BEHAVIOUR_${BEHAVIOUR}=1" APPEND)
project(trial)
