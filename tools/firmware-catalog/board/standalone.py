"""Boot the preview in RAM, read the chosen destination, and reset into SumiOS."""
import argparse
import os
from pathlib import Path
import re
import sys
from serial.tools.list_ports import comports

root=Path(__file__).resolve().parents[1]
repo=Path(os.environ.get("SUMIOS_ROOT",root.parents[1])).resolve()
sys.path.insert(0,str(repo/"targets/s3"))
import run, image

p=argparse.ArgumentParser(description=__doc__)
p.add_argument("--port",required=True)
p.add_argument("--serial")
p.add_argument("--test",action="store_true",help="exercise four scripted key paths in the RAM build")
options=p.parse_args()
port=Path(options.port).resolve()
boards=[d for d in comports() if Path(d.device)==port and (d.vid,d.pid)==(0x303a,0x1001)]
if len(boards)!=1 or (options.serial and options.serial!=boards[0].serial_number):
    raise ValueError("Check the Cardputer port and serial number")
options.port=str(port)
options.expect_native=True
program="walk" if options.test else "selector"
ram=image.decode((root/"private/board"/(program+".bin")).read_bytes())
def work(esp):
    run.download(esp,ram)
    data=run.receive(esp.port,b"@done\n",55)
    times=[int(n,16) for n in re.findall(rb"@logo-us ([0-9a-f]{8})\n",data)]
    actions=re.findall(rb"@(files|settings|guest-intent|home)\n",data)
    print("RAM entry to logo (us)",times)
    print("Selected destinations",actions)
    print("Displayed menu rows",data.count(b"@menu\n"),"cancellation windows",data.count(b"@cancel-window\n"))
    if options.test:
        assert actions==[b"files",b"settings",b"guest-intent",b"home"]
        assert len(times)==4 and all(0<t<1500000 for t in times)
        assert data.count(b"@cancel-window\n")==2
        assert data.count(b"@menu\n")==9
run.temporary(options,work)
