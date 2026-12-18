"""Resolve the USB prototype's pinned dependencies outside the normal firmware project."""
import os
from pathlib import Path
import subprocess
import sys

project = Path(__file__).resolve().parents[2] / "build" / "usb-deps"
main = project / "main"
main.mkdir(parents=True, exist_ok=True)
(project / "CMakeLists.txt").write_text("""cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(usb_deps)
""")
(main / "CMakeLists.txt").write_text("idf_component_register()\n")
(main / "idf_component.yml").write_text("""dependencies:
  espressif/esp_tinyusb: "==2.4.0"
  espressif/tinyusb: "==0.21.0~6"
""")
idf = Path(os.environ["IDF_PATH"]) / "tools" / "idf.py"
subprocess.run([sys.executable, str(idf), "-DIDF_TARGET=esp32s3", "reconfigure"],
               cwd=project, check=True, env={**os.environ, "IDF_COMPONENT_MANAGER": "1"})
