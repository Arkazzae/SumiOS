/* Compile the device's existing Inter glyphs into small, two-bit label masks.
 * There is no font engine in the standalone selector. */
'use strict';
const fs=require('node:fs');
const w=new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(process.argv[2]))).exports;
const enc=new TextEncoder();
function draw(mode,strings) {
  const b=new Uint8Array(w.memory.buffer,w.strings(),12*256);
  b.fill(0);
  strings.forEach((v,i)=>b.set(enc.encode(v),i*256));
  return new Uint8Array(w.memory.buffer,w.draw(mode,0,1,0,0,67),240*135*4);
}
const data=[],labels=[];
function add(name,pixels,x,y,width,height,reverse=false) {
  const points=[];
  let left=width,top=height,right=0,bottom=0;
  for(let j=0;j<height;j++)for(let i=0;i<width;i++){
    let r=pixels[((y+j)*240+x+i)*4];
    const l=Math.round((reverse?255-r:r)/85);
    points.push(l);
    if(l===0)continue;
    left=Math.min(i,left);top=Math.min(j,top);
    right=Math.max(i,right);bottom=Math.max(j,bottom);
  }
  if(left>right)throw Error(name);
  labels.push({name,offset:data.length,w:right-left+1,h:bottom-top+1});
  let bits=0,v=0;
  for(let j=top;j<=bottom;j++)for(let i=left;i<=right;i++){
    v|=points[j*width+i]<<bits;
    bits+=2;
    if(bits===8){data.push(v);bits=v=0}
  }
  if(bits)data.push(v);
}
add("heading",draw(0,["Rozruch","SumiOS"]),0,0,170,28);
for (const [k,v] of Object.entries({home:"SumiOS",guest:"Drugi system",files:"Katalog i pliki",settings:"Ustawienia",cancel:"Esc wraca do menu"})){
  add(k,draw(0,["",v]),56,31,159,22,true);
}
add("hint",draw(3,[]),40,105,160,20);
add("title",draw(1,["Start za chwilę","", "", "Dalej"]),0,0,220,27);
if(data.length>5500)throw Error("Label budget");
console.log('/* Generated locally from SumiOS Inter glyphs. See Inter-OFL.txt. */');
console.log('static const unsigned char glyphs[] = {'+data.join(',')+'};');
console.log('typedef struct {unsigned short offset; unsigned char w,h;} mask_t;');
for(const l of labels)
  console.log('static const mask_t mask_'+l.name+'={'+[l.offset,l.w,l.h].join(',')+'};');
console.error('Label data',data.length,'bytes');
