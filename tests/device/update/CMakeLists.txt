cmake_minimum_required(VERSION 3.22)

# The installer of the update test, or with BEHAVIOUR=good or crash an update it installs, of
# version VERSION. run.py builds all of them with a key made for the test.
set(root ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${root}/components)
set(SDKCONFIG_DEFAULTS "${root}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(PROJECT_VER ${VERSION})

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
idf_build_set_property(COMPILE_DEFINITIONS "BEHAVIOUR_${BEHAVIOUR}=1" APPEND)
project(update)
