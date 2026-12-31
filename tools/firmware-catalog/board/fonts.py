from pathlib import Path
import re,os
root=Path(os.environ['PREVIEW'])
# Only labels from the demo, no local file names or input fields.
letters=" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789ąćęłńóśźżĄĆĘŁŃÓŚŹŻ·?.,-…%/+!()"
for font in ("12_500","12_600","14_500","14_600","15_500","15_600","17_600","19_700"):
    src=Path('components/gfx/assets/font_inter_'+font+'.c').read_text()
    raw=[int(n,16) for n in re.findall(r'0x[0-9a-f]+',src.split('static const gfx_glyph_t')[0])]
    marks=[int(n,16) for n in re.findall(r'0x[0-9a-f]+',src.split('static const uint16_t marks')[1])]
    glyphs=[(int(a),int(b),int(c),chr(int(d,16))) for a,b,c,d in re.findall(r'\{(\d+), (\d+), (\d+)\}, /\* U\+([A-Fa-f0-9]+)',src)]
    print(font,len(glyphs))
    used=sorted(set(letters+'�')&{x[-1] for x in glyphs})
    data=[];rows=[];ranges=[];kept=[]
    def add(offset):
        dest=len(data)
        size=4+((raw[offset]+1)//2)*raw[offset+1]
        data.extend(raw[offset:offset+size])
        return dest
    for letter in used:
        offset,width,mark,_=next(x for x in glyphs if x[-1]==letter)
        if mark: kept.append(add(marks[mark-1]))
        ranges.append('{%d,1,%d}'%(ord(letter),len(rows)))
        rows.append('{%d,%d,%d}'%(add(offset),width,len(kept) if mark else 0))
    with (root/('part-'+font+'.c')).open('w') as f:
        print('#include "gfx/assets.h"\n#include "gfx/font.h"',file=f)
        for t,k,values in [('uint8_t','data',data+[0]*4),('gfx_glyph_t','glyphs',rows),('uint16_t','marks',kept+[0]),('gfx_range_t','ranges',ranges)]:
            print('static const',t,k+'[]={',','.join(map(str,values)),'};',file=f)
        print('const gfx_font_t gfx_font_inter_'+font+'={data,glyphs,marks,ranges,%d,%d};'%(len(used),len(used)-1),file=f)
