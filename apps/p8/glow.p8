pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- glow tide / sumios
-- bring the lantern fish through the reef
function _init()
 cartdata("glow_tide")
 best=dget(0)
 tick=0
 phase=0
 reset()
end

function reset()
 x=25 y=62 score=0 life=3
 grace=0 pulse=0 charge=60
 reef=0
 things={}
 for i=1,7 do
  add(things,{x=80+i*31,y=23+flr(rnd(78)),gem=i%2==1})
 end
end

function _update()
 tick=(tick+1)%240
 if phase!=1 then
  if btnp(4) or btnp(5) then
   reset()
   phase=1
   sfx(0)
  end
  return
 end
 local speed=1+min(1.5,score/20)
 reef=(reef+speed)%128
 if btn(0) then x-=2 end
 if btn(1) then x+=2 end
 if btn(2) then y-=2 end
 if btn(3) then y+=2 end
 x=mid(10,x,119) y=mid(20,y,109)
 grace=max(0,grace-1)
 pulse=max(0,pulse-1)
 charge=min(60,charge+1)
 if (btnp(4) or btnp(5)) and charge==60 then
  charge=0 pulse=15 sfx(1)
 end
 for obj in all(things) do
  obj.x-=speed
  local yy=obj.y+4*sin(tick/60+obj.y/100)
  local dist=abs(x-obj.x)+abs(y-yy)
  if obj.gem and dist<11 then
   score+=1
   charge=min(60,charge+12)
   if score>best then best=score dset(0,best) end
   obj.x=-10
   sfx(0)
  elseif not obj.gem then
   if pulse>0 and dist<38-pulse then
    obj.x=-10
   elseif grace==0 and dist<11 then
    life-=1 grace=35 obj.x=-10
    sfx(2)
    if life==0 then phase=2 end
   end
  end
  if obj.x< -9 then
   obj.x+=217 obj.y=23+flr(rnd(78))
  end
 end
end

function sea()
 cls(1)
 rectfill(0,0,127,11,12)
 for i=0,15 do
  local h=12+3*sin(i/9+tick/120)
  rectfill(i*8,9,i*8+7,h,12)
  line(i*8,6,i*8+5,6,7)
  line(i*8+3,h+4,i*8+7,h+4,13)
 end
 for i=0,31 do
  local u=(i*37-reef/2)%128
  local v=(i*17-tick/2)%120
  if v>22 then
   if i%7==0 then circ(u,v,1,13) else pset(u,v,13) end
  end
 end
 for i=0,16 do
  local u=i*8-flr(reef%8)
  local j=(i+flr(reef/8))%16
  local h=115+(j*13)%9
  rectfill(u,h,u+7,127,0)
  line(u,h,u+7,h,2)
  if j%3==0 then
   line(u+4,h,u+4,h-9,3)
   line(u+3,h-4,u,h-7,3)
   line(u+5,h-3,u+7,h-5,11)
   pset(u+4,h-9,11)
  end
  if j%4==1 then spr(4,u,h-6) end
 end
end

function fish(u,v,scale)
 sspr(0,0,16,8,u-8*scale,v-4*scale,16*scale,8*scale)
 circfill(u-6*scale,v+sin(tick/10)*scale,scale,9)
 circ(u-12*scale,v-2,1,12)
 pset(u-15*scale,v+1,7)
end

function logo()
 local letters={
  {15,16,23,17,15},{16,16,16,16,31},{14,17,17,17,14},{17,17,21,21,10},
  {31,4,4,4,4},{31,4,4,4,31},{30,17,17,17,30},{31,16,30,16,31}}
 for i=1,8 do
  for j=1,5 do
   for k=0,4 do
    if band(letters[i][j],shl(1,4-k))!=0 then
     local u=18+(i-1)%4*24+k*4
     local v=23+flr((i-1)/4)*24+j*4
     rectfill(u+1,v+2,u+4,v+5,2)
     rectfill(u,v,u+3,v+3,7)
     if j>=4 then rectfill(u,v,u+3,v+3,12) end
     if i>4 and j>=4 then rectfill(u,v,u+3,v+3,14) end
    end
   end
  end
 end
end

function _draw()
 sea()
 if phase==0 then
  logo()
  fish(61,85+2*sin(tick/60),2)
  spr(2,89,80)
  spr(3,104,89)
  print("z / x  dive",42,102,10)
  return
 end
 for obj in all(things) do
  local n=3
  if obj.gem then n=2 end
  spr(n,obj.x-4,obj.y-4+4*sin(tick/60+obj.y/100))
 end
 if grace%4<2 then fish(x,y,1) end
 if pulse>0 then circ(x,y,34-2*pulse,7) end
 rectfill(0,0,127,10,0)
 print("pearls "..score,3,3,10)
 rect(48,3,80,7,13)
 rectfill(49,4,49+charge/2,6,12)
 for i=1,life do spr(5,88+10*i,1) end
 if phase==2 then
  rectfill(19,41,108,84,0)
  rect(20,42,107,83,14)
  print("tide out",48,49,7)
  print("best "..best,51,60,10)
  print("z / x  retry",40,72,12)
 end
end
__gfx__
0000000999900000000aa000000ee000000880000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
0090009aaaa9000000a77a0000eeee000089e0800880088000000000000000000000000000000000000000000000000000000000000000000000000000000000
009909aaaaaa90000a7777a00ee77ee00888e8808888888800000000000000000000000000000000000000000000000000000000000000000000000000000000
00099aaa7a0aa900a77777fae7e77e7e00e880008888888800000000000000000000000000000000000000000000000000000000000000000000000000000000
00099aaaaa0aa900a7777ffaeeeeeeee088e08000888888000000000000000000000000000000000000000000000000000000000000000000000000000000000
0099099faaaa90000affffa002222220008e88000088880000000000000000000000000000000000000000000000000000000000000000000000000000000000
00900099fff9000000affa000e0e00e0008e00000008800000000000000000000000000000000000000000000000000000000000000000000000000000000000
0000000099900000000aa000e00e0e00008800000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
__sfx__
00030000280552e035000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
000200001b643126330a6150000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
00040000106530b643056350000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
