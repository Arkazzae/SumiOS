cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Only what main needs, so nothing unused is even compiled.
idf_build_set_property(MINIMAL_BUILD ON)

project(cardos)
