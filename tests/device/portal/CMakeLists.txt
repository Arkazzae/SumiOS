cmake_minimum_required(VERSION 3.22)

# SumiOS with the web portal built in, driven by run.py. ROOT is another tree to build the same test
# against, such as a checkout of `next` without the portal, for the figures to compare with.
if(DEFINED ROOT)
    set(root ${ROOT})
else()
    set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
endif()
set(EXTRA_COMPONENT_DIRS ${root}/components)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER portal-test)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(portal)
