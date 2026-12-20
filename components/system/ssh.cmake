# Registry sources compiled into the firmware. Can also be staged offline in
# <build>/direct-deps. The SHA-256 covers the complete, unmodified archive.
function(ssh_dependency name version object digest)
    set(root "${CMAKE_BINARY_DIR}/direct-deps")
    file(MAKE_DIRECTORY "${root}")
    set(archive "${root}/${name}-${version}.zip")
    if(NOT EXISTS "${archive}")
        file(DOWNLOAD
            "https://components.espressif.com/api/downloads/?object_type=component&object_id=${object}"
            "${archive}.part" EXPECTED_HASH "SHA256=${digest}" TLS_VERIFY ON TIMEOUT 90)
        file(RENAME "${archive}.part" "${archive}")
    endif()
    file(SHA256 "${archive}" downloaded)
    if(NOT downloaded STREQUAL digest)
        message(FATAL_ERROR "Unexpected ${name} archive in ${archive}")
    endif()
    if(NOT EXISTS "${root}/${name}/.sumios-${digest}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${root}")
        # Use the pinned local dependency even in builds without the IDF manager.
        file(REMOVE "${root}/${name}/idf_component.yml")
        file(WRITE "${root}/${name}/.sumios-${digest}" "")
    endif()
    list(APPEND EXTRA_COMPONENT_DIRS "${root}/${name}")
    set(EXTRA_COMPONENT_DIRS "${EXTRA_COMPONENT_DIRS}" PARENT_SCOPE)
endfunction()

ssh_dependency(sock_utils 0.3.1 f117e195-d2c4-4901-9bbf-aadff5a0b60d
               89e0fdec0c161ac96c6583a9075f0768578b301f0bfd4c8c53f64becd4e275a0)
ssh_dependency(libssh 0.12.2 e9b155e7-7f89-4353-bf59-aec97e73fbc7
               135e9b2546bdd90650db29549f1d65b5ef522fa99b421e797f5cc0612ff2acf1)

# ESP-IDF provides no child processes. libssh disables ProxyCommand via
# WITH_EXEC but still links its unused kill/waitpid cleanup on Unix.
# Apply the matching guard only in the verified, extracted build copy.
set(ssh_socket "${CMAKE_BINARY_DIR}/direct-deps/libssh/libssh-mirror/src/socket.c")
file(READ "${ssh_socket}" socket_source)
set(proxy_cleanup "    /* If the proxy command still runs try to kill it */")
string(REPLACE "#ifndef _WIN32\n${proxy_cleanup}"
               "#if !defined(_WIN32) && defined(WITH_EXEC)\n${proxy_cleanup}"
               socket_patched "${socket_source}")
if(NOT socket_source STREQUAL socket_patched)
    file(WRITE "${ssh_socket}" "${socket_patched}")
endif()
