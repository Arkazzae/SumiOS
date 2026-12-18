"""Fetch the two pinned source archives for the experimental firmware only."""
import hashlib
from pathlib import Path
import shutil
import tarfile
import urllib.request

import buffers
import regions

root = Path(__file__).resolve().parents[2] / "build/vpn-deps"


def unpack(name, source, digest, member_root, component):
    archive = root / ("sumi-" + name + ".tgz")
    if not archive.exists():
        with urllib.request.urlopen("https://codeload.github.com/" + source, timeout=60) as response:
            data = response.read()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{name} download integrity check failed")
        archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
        raise ValueError(f"{archive} integrity check failed")
    dest = root / component
    if dest.exists():
        shutil.rmtree(dest)
    with tarfile.open(archive) as tar:
        for member in tar:
            _, _, path = member.name.partition("/")
            if not member.isfile() or not path.startswith(member_root):
                continue
            member.name = path[len(member_root):]
            if member.name != "idf_component.yml":
                tar.extract(member, dest, filter="data")
    return dest


root.mkdir(parents=True, exist_ok=True)
ml = unpack("ml", "CamM2325/microlink/tar.gz/ebfd26ac770422f84492756efc298a11363d0f30",
            "287d6b4a713b86465915e6b4855ee8dc5cbc421f603d697a507466e286034ae6",
            "components/microlink/", "microlink")
json = unpack("cjson", "DaveGamble/cJSON/tar.gz/refs/tags/v1.7.19",
              "7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562",
              "", "espressif__cjson")
(json / "CMakeLists.txt").write_text('idf_component_register(SRCS "cJSON.c" INCLUDE_DIRS ".")\n')
# SumiOS uses the named settings partition. Keep all other namespaces intact.
for name in ["microlink", "ml_peer_nvs", "ml_config_httpd"]:
    path = ml / "src" / (name + ".c")
    path.write_text(path.read_text().replace("nvs_open(", 'nvs_open_from_partition("settings", '))
with (ml / "CMakeLists.txt").open("a") as cmake:
    cmake.write('\ntarget_compile_definitions(${COMPONENT_LIB} PRIVATE LOG_LOCAL_LEVEL=0)\n')

# No PSRAM. Keep one relay per region, and size WireGuard slots to the actual peer limit.
def substitute(path, old, new):
    source = path.read_text()
    if source.count(old) != 1:
        raise ValueError(f"Unexpected upstream content in {path}")
    path.write_text(source.replace(old, new))


internal = ml / "include/microlink_internal.h"
substitute(internal, "ML_MAX_DERP_NODES       4", "ML_MAX_DERP_NODES       1")
substitute(internal, "ML_PEER_UPDATE_QUEUE_DEPTH 400", "ML_PEER_UPDATE_QUEUE_DEPTH 16")
substitute(internal, "ML_WG_RX_QUEUE_DEPTH    64", "ML_WG_RX_QUEUE_DEPTH    12")
substitute(ml / "components/wireguard_lwip/src/wireguard-platform.h",
           "CONFIG_ML_MAX_PEERS > 16", "CONFIG_ML_MAX_PEERS > 0")

# Keep the handshake timestamp floor across reboots on SumiOS's named partition.
wg_src = ml / "components/wireguard_lwip/src"
platform = wg_src / "wireguard-platform-esp32.c"
platform.write_text(platform.read_text().replace("nvs_open(", 'nvs_open_from_partition("settings", '))
# Discard the temporary decoded key on the task stack as well as the device on shutdown.
substitute(wg_src / "wireguardif.c",
           "\treturn result;\n}\n\nvoid wireguardif_peer_init(",
           "\tcrypto_zero(private_key, sizeof(private_key));\n\treturn result;\n}\n\nvoid wireguardif_peer_init(")

# A loopback poll can be posted behind the callback removing the interface.
# MicroLink already clears the pbuf queue. Keep its netif alive until the poll drains.
manager = ml / "src/ml_wg_mgr.c"
substitute(manager, "static void wg_teardown_interface(microlink_t *ml) {",
           "static void wg_drained(void *arg) { (void)arg; }\n\n"
           "static void wg_teardown_interface(microlink_t *ml) {")
substitute(manager, "    vSemaphoreDelete(ctx.done);\n    free(netif);",
           "    vSemaphoreDelete(ctx.done);\n"
           "    while (tcpip_callback_wait(wg_drained, NULL) != ERR_OK)\n"
           "        vTaskDelay(pdMS_TO_TICKS(50));\n"
           "    free(netif);")

buffers.apply(ml, substitute)
regions.apply(ml, substitute)
