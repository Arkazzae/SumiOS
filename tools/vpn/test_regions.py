"""Host tests for the pinned, prepared MicroLink and cJSON sources. No network or device."""
from pathlib import Path
import json
import subprocess
import tempfile

here = Path(__file__).resolve().parent
deps = here.parents[1] / "build/vpn-deps"
ml, cj = deps / "microlink", deps / "espressif__cjson"
coord = ml / "src/ml_coord.c"
if not coord.exists() or "static cJSON *read_control_map(" not in coord.read_text():
    raise SystemExit("Run python tools/vpn/prepare.py first")
coord = coord.read_text()
header = (ml / "include/microlink_internal.h").read_text()


def section(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


types = section(header, "#define ML_MAX_DERP_REGIONS", "} ml_derp_region_t;") + "} ml_derp_region_t;"
parser = section(coord, "typedef struct {\n    ml_derp_region_t *regions;", "/* MapResponse bodies")
delta = section(coord, "static bool lp_handle_message(", "/* Read one Noise frame and append")
regions = {str(r): dict(RegionID=r, RegionCode=f"c{r}", RegionName=f"Region {r}",
                        Nodes=[dict(Name=f"{r}{j}", RegionID=r, HostName=f"node{r}-{j}.example.test",
                                    IPv4="192.0.2.1", IPv6="2001:db8::1", STUNOnly=False,
                                    DERPPort=443) for j in range(3)]) for r in range(1, 33)}
policy = [dict(SrcIPs=["*"], DstPorts=[dict(IP="*", Ports=dict(First=0, Last=65535))])]
fixture = dict(DERPMap=dict(Regions=regions), Peers=[dict(ID=i, Name=f"peer{i}") for i in range(3)],
               PacketFilter=policy, Other=dict(DERPMap=dict(Regions={"keep": True})))

with tempfile.TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp / "model.h").write_text(types)
    (temp / "parser.h").write_text(parser + delta)
    binary = temp / "test"
    subprocess.run(["cc", "-std=c17", "-O1", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-deprecated-declarations",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-DCONFIG_ML_FILTER_MAX_ENTRIES=128", "-I", temp, "-I", cj, "-I", ml / "include",
                    Path(__file__).with_suffix(".c"), ml / "src/ml_filter.c", ml / "src/ml_routes.c",
                    cj / "cJSON.c", "-o", binary], check=True)
    subprocess.run([binary], input=json.dumps(fixture, separators=(",", ":")).encode(), check=True)
