idf_component_register(
    SRCS "src/cities.c" "src/drive.c" "src/editors.c" "src/find.c" "src/games.c" "src/home.c"
         "src/launcher.c" "src/live.c" "src/search.c" "src/settings.c" "src/setup.c" "src/shell.c"
         "src/store.c" "src/update.c" "src/words.c"
    INCLUDE_DIRS "include" "../../sdk/include"
    REQUIRES gfx ui)

# The texts in every language, made from text/*.json. See docs/translating.md.
set(repo "${CMAKE_CURRENT_LIST_DIR}/../..")
set(made "${CMAKE_CURRENT_BINARY_DIR}/text")
file(GLOB texts CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/text/*.json")
idf_build_get_property(python PYTHON)
add_custom_command(
    OUTPUT "${made}/text.c" "${made}/text.h"
    COMMAND "${python}" "${repo}/tools/text/make.py" "${CMAKE_CURRENT_LIST_DIR}/text" "${made}"
    # The folder itself, so that a file taken away counts too.
    DEPENDS "${CMAKE_CURRENT_LIST_DIR}/text" ${texts} "${repo}/tools/text/make.py"
            "${repo}/components/gfx/assets/latin.c"
    VERBATIM)
target_sources(${COMPONENT_LIB} PRIVATE "${made}/text.c")
# Public, so that the system says its own words in the same languages.
target_include_directories(${COMPONENT_LIB} PUBLIC "${made}")
