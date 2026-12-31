from pathlib import Path
from playwright.sync_api import sync_playwright
import sys
root=Path(__file__).resolve().parents[1]
with sync_playwright() as pw:
    browser=pw.chromium.launch(executable_path=next((Path.home()/".cache/ms-playwright").glob("chromium_headless_shell-*/chrome-headless-shell-*/chrome-headless-shell"),"/usr/bin/chromium"),headless=True,args=["--disable-dev-shm-usage"])
    p=browser.new_page(viewport={"width":1440,"height":975},offline=True)
    p.on("pageerror",lambda e: print(e))
    p.on("console",lambda msg:print(msg.text[:240]) if msg.type=="error" else None)
    p.goto((root/"index.html").as_uri())
    p.wait_for_selector("body[data-ready=true]",timeout=3000)
    for n in sys.argv[1:] or ("1440","375","lab"):
        width=int(n) if n!="lab" else 1440
        p.set_viewport_size({"width":width,"height":975})
        if n=="lab":
            p.click("#evidence")
            p.locator("#results summary").first.click()
        p.screenshot(path=str(root/"private"/(n+".png")),full_page=True)
    browser.close()
