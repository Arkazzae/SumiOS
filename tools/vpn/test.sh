#!/bin/sh
set -eu
mkdir -p build
cc -std=c17 -Wall -Wextra -Werror -Icomponents/system/include -Icomponents/vpn/include -Isdk/include \
    tools/vpn/test_sdk.c components/system/src/vpn.c -o build/test-vpn-sdk
build/test-vpn-sdk
cc -std=c17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Icomponents/vpn -Icomponents/vpn/include tools/vpn/test_wg.c components/vpn/wg_profile.c \
    components/vpn/wg_transport.c -o build/test-vpn-wg
build/test-vpn-wg
cc -std=c17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Icomponents/vpn -Icomponents/vpn/include tools/vpn/test_openvpn.c components/vpn/openvpn.c \
    -o build/test-vpn-openvpn
build/test-vpn-openvpn
