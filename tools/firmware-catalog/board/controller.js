/* Node drives the same example as the web UI. The board independently
 * calculates every early decision and draws all frames with the firmware UI. */
const fs=require('node:fs');
const CATALOG=JSON.parse(fs.readFileSync('catalog.json','utf8'));
const wasm=new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync('private/screen.wasm'))).exports;
let decisions=[];
const m=new Flow(()=>{},(state,key,flags)=>{
  const result=wasm.quick_step(state,key,flags);
  decisions.push([state,key,flags,result]);
  return result;
});
const stdin=require('node:readline').createInterface({input:process.stdin});
stdin.on('line',line=>{
  if(line==='boot')m.reboot();
  else if(line==='reset')m.reset();
  else if(line.startsWith('case '))m.reset(line.slice(5));
  else if(line==='wifi')m.toggleWifi();
  else if(line==='sd')m.toggleSD();
  else if(line)m.key(line);
  const {p,active,lines,params}=descriptor(m);
  console.log(JSON.stringify({lines,params,job:m.job,focus:active?.label,decisions}));
  decisions=[];
});
stdin.on('close',()=>process.exit(0));
