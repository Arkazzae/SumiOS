# BOOKS is the folder where run.py made the books. They are written to the card from here.
idf_component_register(
    SRCS "main.c"
    PRIV_INCLUDE_DIRS "../../../../apps/reader"
    PRIV_REQUIRES board esp_mm esp_partition esp_timer app_update gfx heap system
    EMBED_FILES ${BOOKS}/novel.epub ${BOOKS}/chapters.epub ${BOOKS}/plain.txt ${BOOKS}/xml.epub)

# The system runs the app as it runs an installed one, but finds it where this test mapped it, and
# tells this test instead of the keyboard when a call has returned.
foreach(name apps_catalog apps_map apps_unmap apps_mapped keyboard_wake)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${name}")
endforeach()
