# Only the parts that need no device. Nothing requires it yet.
idf_component_register(
    SRCS "src/auth.c" "src/json.c" "src/name.c" "src/path.c" "src/request.c" "src/screen.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "../../sdk/include"
    PRIV_REQUIRES update)
