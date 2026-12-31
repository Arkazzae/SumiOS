"""Exercise the stand-alone HTML in an offline browser with real clicks and drops."""
from pathlib import Path
from playwright.sync_api import sync_playwright
import os
import sys

root=Path(__file__).resolve().parents[1]
repo=Path(os.environ.get("SUMIOS_ROOT",root.parents[1])).resolve()
out=root/"private"
out.mkdir(exist_ok=True)
chrome=next((Path.home()/".cache/ms-playwright").glob("chromium_headless_shell-*/chrome-headless-shell-*/chrome-headless-shell"),"/usr/bin/chromium")
errors=[]
requests=[]
with sync_playwright() as pw:
    b=pw.chromium.launch(executable_path=chrome,headless=True,args=["--disable-dev-shm-usage"])
    p=b.new_page(viewport={"width":1440,"height":975},offline=True)
    p.on("pageerror",lambda e: errors.append(str(e)))
    p.on("request",lambda req: requests.append(req.url) if req.url.startswith("http") else None)
    p.goto((root/"index.html").as_uri())
    p.wait_for_selector("body[data-ready=true]",timeout=3000)
    def fits():
        assert p.evaluate("document.documentElement.scrollWidth<=innerWidth")
        assert p.evaluate("[...document.querySelectorAll('button:not([hidden])')].every(b=>b.scrollWidth<=b.clientWidth+1)")
    def capture(name):
        p.locator(".glass").screenshot(path=str(out/(name+".png")))
    def expect(title):
        p.wait_for_function("title=>flow.page.title===title",arg=title,timeout=5000)
    def click(label):
        p.locator("#hits").get_by_role("button",name=label,exact=True).click(timeout=1500)
    for width in [320,375,430,700,795,989,1440]:
        p.set_viewport_size({"width":width,"height":950})
        fits()
        if width in (375,1440):
            p.screenshot(path=str(out/(str(width)+".png")),full_page=True)
    p.click("#restart")
    p.keyboard.press("Escape")
    expect("Rozruch")
    capture("boot")
    click("Ustawienia")
    click("Pamięć")
    expect("Pamięć")
    p.keyboard.press("Escape")
    expect("Ustawienia")
    p.keyboard.press("Escape")
    expect("Rozruch")
    click("Katalog i pliki")
    click("Katalog online")
    expect("Połącz z Wi-Fi")
    capture("wifi")
    click("Dom")
    expect("Katalog online")
    click("Orbita")
    capture("detail")
    click("Pobierz")
    assert p.locator("#fileList").get_by_text("Plik roboczy").count()==1
    expect("Plik na karcie")
    capture("saved")
    click("Później")
    p.click("#wifi")
    click("Wgraj z karty")
    click("orbita-1.2.bin")
    expect("orbita-1.2.bin")
    click("Dalej")
    expect("Wgrać system?")
    capture("warning")
    click("Wgraj")
    expect("Gotowe do startu")
    click("Później")
    p.click("#restart")
    p.keyboard.press("Escape")
    expect("Rozruch")
    capture("boot-second")
    click("Orbita")
    p.keyboard.press("Escape")
    expect("Rozruch")
    p.click("#evidence")
    for width in (320,375,1440):
        p.set_viewport_size({"width":width,"height":960})
        p.locator("#results details").first.evaluate("n=>n.open=true")
        fits()
        if width==1440: p.screenshot(path=str(out/"lab.png"),full_page=True)
    p.click("#tryActual")
    expect("Katalog online")
    assert p.locator("#hits").get_by_role("button",name="Orbita").count()==0
    p.click("#reset")
    def upload(filename,fragment):
        p.locator("#input").set_input_files(filename)
        p.wait_for_function("fragment=>document.getElementById('diagnostic').textContent.includes(fragment)",arg=fragment,timeout=2200)
    upload({"name":"pusty.bin","mimeType":"application/octet-stream","buffer":b""},"pusty")
    upload({"name":"zly.app","mimeType":"application/octet-stream","buffer":b"test"},"nagłówek")
    upload({"name":"zly.bin","mimeType":"application/octet-stream","buffer":b"test"},"obraz")
    assert p.locator(".file").count()==2
    app=repo/"store/calculator/1.2.2.app"
    if app.exists():
        upload(str(app),"CRC pakietu")
        altered=bytearray(app.read_bytes())
        altered[-2]^=128
        upload({"name":"zmiana.app","mimeType":"application/octet-stream","buffer":bytes(altered)},"CRC pakietu jest błędna")
        assert p.locator(".file").count()==3
    for f in out.glob("*.bin"):
        if f.name not in [r["asset"] for r in p.evaluate("REPORT")]:continue
        upload(str(f),"Struktura obrazu jest poprawna.")
        assert p.evaluate("flow.files.at(-1).hash===REPORT.find(r=>r.asset===flow.files.at(-1).bin).sha256")
        assert p.evaluate("flow.files.at(-1).flash_bytes===REPORT.find(r=>r.asset===flow.files.at(-1).bin).probe.flash_bytes")
    p.set_viewport_size({"width":375,"height":820})
    fits()
    p.click("#reset")
    click("Własne apki")
    click("stoper.app")
    click("Włącz")
    capture("app")
    click("Dodaj")
    expect("Dodano do apek")
    p.keyboard.press("Escape")
    p.keyboard.press("Escape")
    expect("Wybór systemu")
    assert not errors,errors
    assert not requests,requests
    print("7 viewport widths / Esc / Wi-Fi / card / files / boot / apps / zero browser requests OK")
    b.close()
