'use strict';
const fs=require("node:fs"),vm=require("node:vm"),assert=require("node:assert/strict");
process.chdir(require("node:path").resolve(__dirname,".."));
const w=new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync("private/screen.wasm"))).exports;
let now=0,id=0,n=0;
const timers=new Map();
const env={
 CATALOG:JSON.parse(fs.readFileSync("catalog.json","utf8")),performance:{now:()=>now},
 setTimeout:(f,ms)=>{timers.set(++id,{f,at:now+ms});return id},
 clearTimeout:i=>timers.delete(i)
};
vm.createContext(env);
vm.runInContext(fs.readFileSync("ui/model.js","utf8")+"\nthis.Control=Flow;this.frame=descriptor;",env);
const warnings=new Set();
function inspect(m) {
  const {p,lines,items,params}=env.frame(m);
  const buffer=new Uint8Array(w.memory.buffer,w.strings(),12*256);
  buffer.fill(0);
  lines.forEach((v,i)=>{ if(v) buffer.set(new TextEncoder().encode(v),i*256) });
  const chk=(i,font,limit)=>{
    const measured=w.width(i,font);
    if(measured>limit) warnings.add(JSON.stringify([p.title,i,lines[i],measured,limit]));
  };
  if(p.mode===0){
    chk(0,1,170);
    for(let i=0;i<items.length;i++){
      chk(i*2+2,0,80);
      chk(i*2+1,2,157-w.width(i*2+2,0));
    }
  } else if(p.mode===1) {
    chk(0,1,216);
    if(w.wrapped()>224)warnings.add('body '+lines[1]+' '+w.wrapped());
    chk(2,3,216);
  } else if(p.mode===2) {
    chk(0,5,232);chk(1,0,232);chk(2,0,232);chk(5,4,104);
  }
  if(p.mode===1||p.mode===2) {chk(3,4,items.length===2?99:220);chk(4,4,99)}
  if(p.percent===undefined||p.percent===0)w.draw(...params);
  ++n;
}
let decisions=0;
const c=new env.Control(inspect,(...args)=>{decisions++;return w.quick_step(...args)});
const tick=ms=>{
 const end=now+ms;
 for(let limit=0;limit<2000;limit++){
    const [item]=[...timers].filter(([,timer])=>timer.at<=end).sort((a,b)=>a[1].at-b[1].at);
    if(!item){now=end;return}
    timers.delete(item[0]);
    now=item[1].at;
    item[1].f();
 }
 assert.fail("loop");
};
const key=k=>c.key(k);
const enter=()=>key("Enter");
const esc=()=>key("Escape");
const down=()=>key("ArrowDown");
const up=()=>key("ArrowUp");
const check=(title,label=null)=>{
  assert.equal(c.page.title,title);
  if(label!==null)assert.equal(c.page.options[c.page.index].label,label);
};
function open(i=0,scenario="normal",sd=true) {
 c.reset(scenario);
 if(!sd)c.toggleSD();
 enter();check("Połącz z Wi-Fi");
 enter();tick(1500);check("Katalog online");
 for(let j=0;j<i;j++)down();
 enter();check(["Orbita 1.2","Fala 2.0","Piksel 1.1"][i],"Pobierz");
}
open();enter();assert.ok(c.part);esc();tick(2500);check("Orbita 1.2");assert.equal(c.part,null);assert.equal(c.files.length,2);
enter();tick(800);c.toggleWifi();tick(2600);check("Brak połączenia");assert.equal(c.files.length,2);
open();enter();tick(1680);c.toggleSD();tick(500);check("Brak karty");assert.equal(c.part,null);assert.equal(c.files.length,2);
open(0,"normal",false);enter();check("Brak karty");esc();check("Orbita 1.2");
open(0,"hash");enter();tick(2400);check("Błąd pobierania");assert.equal(c.files.length,2);assert.equal(c.guest,null);
open(1,"full");enter();check("Brak miejsca");assert.equal(c.files.length,2);
open(1);c.files.push({bin:'FALA-2.0.bin'});enter();check("Plik już istnieje");assert.equal(c.files.length,3);
c.reset("lost");enter();enter();tick(1200);check("Nie połączono");esc();esc();check("Wybór systemu","Katalog online");
c.reset("signature");enter();enter();tick(1200);check("Błędny podpis");assert.equal(c.files.length,2);
c.reset("real");enter();enter();tick(1200);
if(!env.CATALOG.firmware.length) {
 check("Katalog online","Wróć");down();enter();check("Wgraj z karty","moj-os.bin");esc();check("Katalog online");
}
open(0);enter();tick(2500);check("Plik na karcie","Później");assert.equal(c.guest,null);
assert.equal(c.files.length,3);enter();up();enter();tick(800);enter();check("Orbita 1.2","Otwórz plik");
enter();tick(650);check("orbita-1.2.bin","Wróć");esc();esc();esc();c.toggleWifi();assert.equal(c.wifi,"");
down();enter();down();enter();tick(650);check("orbita-1.2.bin");down();enter();check("Wgrać system?","Anuluj");enter();assert.equal(c.guest,null);
down();enter();down();enter();tick(200);esc();assert.equal(c.job,"install");tick(1600);check("Gotowe do startu");
assert.equal(c.guest.id,"orbita");down();enter();tick(500);esc();check("Rozruch","Orbita");
enter();tick(999);check("Orbita","Reset do SumiOS");enter();tick(2200);check("SumiOS działa");
enter();down();enter();down();enter();check("Usunąć system?","Anuluj");esc();assert.equal(c.guest.id,"orbita");
down();enter();down();enter();tick(900);assert.equal(c.guest,null);assert.equal(c.files.length,3);
open(2,"existing");enter();tick(2300);down();enter();tick(700);down();enter();check("Zastąpić system?","Anuluj");down();enter();check("Wgrać system?","Anuluj");
esc();check("Zastąpić system?");esc();check("piksel-1.1.bin");assert.equal(c.guest.id,"zegar");
for(const scenario of ["noBackup","slot"]){
 open(0,scenario);enter();tick(2200);down();enter();tick(700);down();enter();
 if(scenario==="slot"){
   check("Najpierw restart","Anuluj");down();enter();tick(650);check("orbita-1.2.bin");assert.equal(c.slotB,false);
 }else check("Brak kopii apek");
 assert.equal(c.guest,null);
}
c.reset();down();down();enter();check('Własne apki','stoper.app');enter();esc();assert.equal(c.appsAllowed,false);
enter();down();enter();check("Zezwolić apce?","Anuluj");esc();assert.equal(c.added.length,0);
enter();down();enter();check("Dodano do apek");assert.equal(c.added.length,1);assert.equal(c.wifi,"");
esc();esc();check("Wybór systemu","Własne apki");c.toggleSD();enter();check("Brak karty");
c.reset();c.reboot();tick(400);esc();check("Rozruch","SumiOS");tick(9000);down();check("Rozruch","Katalog i pliki");
tick(9999);down();enter();check("Ustawienia");enter();check("Ustawienia","Wi-Fi");down();enter();check("Pamięć");
esc();down();enter();check("Wybór systemu");esc();check("Ustawienia","Wybór systemu");esc();check("Rozruch","Ustawienia");
tick(10001);check("SumiOS działa");c.reboot();tick(2100);check("SumiOS działa");
console.log(n,"renders,",decisions,"boot decisions. Layout warnings:",warnings.size);
for(const line of warnings)console.log(line);
assert.equal(warnings.size,0);
