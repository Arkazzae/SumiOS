"""Display-only RAM preview. Connect just one Cardputer ADV, and close serial monitors."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time
from types import SimpleNamespace

root = Path(__file__).resolve().parents[1]
project = Path(os.environ.get("SUMIOS_ROOT", root.parents[1])).resolve()
sys.path.insert(0,str(project / "targets/s3"))
import run, image

keys = {b'E':'Escape', b'Y':'Enter', b'U':'ArrowUp', b'D':'ArrowDown', b'L':'ArrowLeft', b'R':'ArrowRight'}
class Bridge:
    def __init__(self, process, line):
        self.proc, self.line = process, line
        self.previous = None
        self.frames = self.decisions = 0

    def send(self,data):
        if self.line.write(data) != len(data):
            raise RuntimeError("Incomplete USB transmission")

    def exchange(self,command=""):
        self.proc.stdin.write(command+"\n")
        self.proc.stdin.flush()
        result = json.loads(self.proc.stdout.readline())
        for state,key,flags,want in result["decisions"]:
            if self.line:
                self.send(b"B"+bytes([state,key,flags]))
                if self.line.read(2) != bytes([65+want,10]):
                    raise RuntimeError("Boot selection disagrees with host")
            self.decisions += 1
        packet = b"F"+bytes(result["params"])
        strings = result["lines"]
        assert len(strings) <= 12
        for word in strings + [""]*(12-len(strings)):
            text = (word or "").encode()
            assert len(text)<=255 and b'\0' not in text
            packet += bytes([len(text)]) + text
        if packet != self.previous:
            if self.line:
                self.send(packet)
                run.receive(self.line,b"@ok\n",1)
            self.frames+=1
            self.previous=packet
        return result

    def walk(self,delay):
        # The key presses drive the preview only. No path reaches a real write.
        def step(command,title,focus=None,wait=True):
            state = self.exchange(command)
            timeout=time.monotonic()+6
            while state["job"] and wait:
                if time.monotonic()>timeout: raise RuntimeError("Stuck "+str(state))
                time.sleep(.075)
                state=self.exchange()
            assert title==state["lines"][0] and (focus is None or focus==state.get("focus")), state
            print(f"{command or 'start':>10}   {title}   {state.get('focus','')}",flush=True)
            if delay: time.sleep(delay)
        step("boot","SumiOS",wait=False)
        step("Escape","Rozruch","SumiOS")
        step("ArrowDown","Rozruch","Katalog i pliki")
        step("ArrowDown","Rozruch","Ustawienia")
        step("Enter","Ustawienia","Wi-Fi")
        step("ArrowDown","Ustawienia","Pamięć")
        step("Enter","Pamięć")
        step("Escape","Ustawienia","Pamięć")
        step("Escape","Rozruch","Ustawienia")
        step("ArrowUp","Rozruch","Katalog i pliki")
        step("Enter","Wybór systemu","Katalog online")
        step("Enter","Połącz z Wi-Fi")
        step("Enter","Katalog online","Orbita")
        step("Enter","Orbita 1.2","Pobierz")
        step("Enter","Plik na karcie","Później")
        step("Enter","Wybór systemu","Wgraj z karty")
        step("wifi","Wybór systemu","Wgraj z karty")
        step("Enter","Wgraj z karty","moj-os.bin")
        step("ArrowDown","Wgraj z karty","orbita-1.2.bin")
        step("Enter","orbita-1.2.bin","Wróć")
        step("ArrowRight","orbita-1.2.bin","Dalej")
        step("Enter","Wgrać system?","Anuluj")
        step("Escape","orbita-1.2.bin","Wróć")
        step("Escape","Wgraj z karty","orbita-1.2.bin")
        step("Escape","Wybór systemu","Wgraj z karty")
        step("ArrowDown","Wybór systemu","Własne apki")
        step("Enter","Własne apki","stoper.app")
        step("Enter","Własne apki","Anuluj")
        step("ArrowRight","Własne apki","Włącz")
        step("Enter","Zezwolić apce?","Anuluj")
        step("Escape","Własne apki","stoper.app")
        step("case existing","Wybór systemu")
        step("boot","SumiOS",wait=False)
        step("Escape","Rozruch","SumiOS")
        step("ArrowDown","Rozruch","Zegar")
        step("Enter","Start za chwilę",wait=False)
        step("Escape","Rozruch","Zegar")
        step("Enter","Zegar","Reset do SumiOS")
        step("Enter","SumiOS działa")
        step("reset","Wybór systemu","Katalog online")

    def live(self, seconds):
        self.exchange("reset")
        end=time.monotonic()+seconds
        while time.monotonic() < end:
            self.send(b"K")
            msg=self.line.read(2)
            if len(msg)!=2 or not msg.endswith(b"\n") or msg[:1] not in (*keys,b"."):
                raise RuntimeError("Unexpected key report")
            self.exchange(keys.get(msg[:1],""))
            time.sleep(.04)


def run_demo(options):
    code = (root/"ui/model.js").read_text()+"\n"+(root/"board/controller.js").read_text()
    with subprocess.Popen(["node","-e",code],cwd=root,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE) as node:
        try:
            if not options.port:
                sim=Bridge(node,None)
                sim.walk(0)
                print("Offline rehearsal",sim.frames,"frames",sim.decisions,"decisions")
                return
            from serial.tools.list_ports import comports
            path=Path(options.port).resolve()
            boards=[p for p in comports() if Path(p.device)==path and (p.vid,p.pid)==(0x303a,0x1001)]
            if len(boards)!=1 or (options.serial and options.serial!=boards[0].serial_number):
                raise ValueError("Check the Cardputer port and serial number")
            binary=image.decode((root/"private/board/preview.bin").read_bytes())
            def work(esp):
                run.download(esp,binary)
                run.receive(esp.port,b"@catalog-ready\n",5)
                print("ADV panel and keyboard ready",flush=True)
                sim=Bridge(node,esp.port)
                if not options.only_live:
                    sim.walk(options.delay)
                if options.live:
                    sim.live(options.live)
                sim.send(b"Q")
                run.receive(esp.port,b"@done\n",2)
                print("LCD readback OK",sim.frames,"frames",sim.decisions,"boot decisions",flush=True)
            run.temporary(SimpleNamespace(port=str(path),expect_native=True),work)
        finally:
            node.terminate()

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port")
    p.add_argument("--serial")
    p.add_argument("--delay",type=float,default=.43)
    p.add_argument("--live",type=int,default=0)
    p.add_argument("--only-live",action="store_true")
    args=p.parse_args()
    if not 0<=args.delay<.8 or not 0<=args.live<=300: p.error("duration")
    run_demo(args)
