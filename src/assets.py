import cairocffi as c, math
S=64
def mask(f):
    s=c.ImageSurface(c.FORMAT_A8,S,S); x=c.Context(s); x.scale(S/24,S/24); x.set_source_rgba(1,1,1,1); x.set_line_width(2); x.set_line_cap(c.LINE_CAP_ROUND); x.set_line_join(c.LINE_JOIN_ROUND); f(x)
    st=s.get_stride(); d=bytes(s.get_data()); return b''.join(d[y*st:y*st+S] for y in range(S))
def poly(x,p,close=True):
    x.move_to(*p[0]); [x.line_to(*q) for q in p[1:]]; close and x.close_path()
def rr(x,a,b,w,h,r):
    x.new_sub_path(); x.arc(a+w-r,b+r,r,-math.pi/2,0); x.arc(a+w-r,b+h-r,r,0,math.pi/2); x.arc(a+r,b+h-r,r,math.pi/2,math.pi); x.arc(a+r,b+r,r,math.pi,1.5*math.pi); x.close_path()
I={}
def ic(n):
    def d(f): I[n]=mask(f)
    return d
@ic('Play')
def _(x): x.set_line_width(1.5); poly(x,[(8,5),(19,12),(8,19)]); x.fill_preserve(); x.stroke()
@ic('Pause')
def _(x): rr(x,6.5,5,4,14,1.2); rr(x,13.5,5,4,14,1.2); x.fill()
def skip(x,s):
    x.save(); 
    if s<0: x.translate(24,0); x.scale(-1,1)
    x.arc(12,13,7.6,-math.pi*0.5,math.pi*1.12); x.stroke(); poly(x,[(12,1.4),(16.6,5.4),(12,9.4)]); x.fill(); x.restore()
    x.select_font_face('Inter',weight=c.FONT_WEIGHT_BOLD); x.set_font_size(7.4); e=x.text_extents('10'); x.move_to(12-e[2]/2-e[0],15.8); x.show_text('10')
@ic('Fwd')
def _(x): skip(x,1)
@ic('Back')
def _(x): skip(x,-1)
def heart(x): x.move_to(12,20.3); x.curve_to(5,15,2.8,11.8,2.8,8.5); x.curve_to(2.8,5.6,5,3.8,7.5,3.8); x.curve_to(9.4,3.8,11.1,4.8,12,6.5); x.curve_to(12.9,4.8,14.6,3.8,16.5,3.8); x.curve_to(19,3.8,21.2,5.6,21.2,8.5); x.curve_to(21.2,11.8,19,15,12,20.3); x.close_path()
@ic('Heart')
def _(x): heart(x); x.stroke()
@ic('HeartFull')
def _(x): heart(x); x.fill_preserve(); x.stroke()
@ic('Search')
def _(x): x.set_line_width(2.2); x.arc(10.5,10.5,6.5,0,7); x.stroke(); x.move_to(15.4,15.4); x.line_to(20.5,20.5); x.stroke()
@ic('Video')
def _(x): rr(x,2.5,5,19,14,3.4); x.stroke(); poly(x,[(10,8.8),(15.2,12),(10,15.2)]); x.fill()
@ic('Live')
def _(x):
    x.arc(12,12,2.4,0,7); x.fill()
    for r in(5.6,9.4):
        x.arc(12,12,r,-math.pi/4,math.pi/4); x.stroke(); x.arc(12,12,r,math.pi*.75,math.pi*1.25); x.stroke()
@ic('Gear')
def _(x):
    n=8
    for i in range(n*2):
        a=math.pi*i/n; 
        for k,da in((0,-.13),(1,.13)):
            r=9.9 if i%2==0 else 7.4
            p=(12+r*math.cos(a+da),12+r*math.sin(a+da)); x.line_to(*p) if i or k else x.move_to(*p)
    x.close_path(); x.stroke(); x.arc(12,12,3,0,7); x.stroke()
@ic('Tv')
def _(x): rr(x,2.5,4.5,19,12.5,2); x.stroke(); x.move_to(8,20.5); x.line_to(16,20.5); x.stroke()
@ic('Phone')
def _(x): rr(x,6.5,2.5,11,19,2.6); x.stroke(); x.move_to(10.8,18.3); x.line_to(13.2,18.3); x.stroke()
@ic('Pip')
def _(x): rr(x,2.5,4.5,19,15,2.4); x.stroke(); rr(x,11.5,6.8,7.8,5.6,1); x.fill()
@ic('Close')
def _(x): x.set_line_width(2.2); x.move_to(6,6); x.line_to(18,18); x.stroke(); x.move_to(18,6); x.line_to(6,18); x.stroke()
@ic('Volume')
def _(x): poly(x,[(3.5,9.5),(7,9.5),(11.5,5.6),(11.5,18.4),(7,14.5),(3.5,14.5)]); x.fill_preserve(); x.set_line_width(1.2); x.stroke(); x.set_line_width(2); x.arc(12,12,4.2,-.75,.75); x.stroke(); x.arc(12,12,8,-.8,.8); x.stroke()
@ic('Full')
def _(x):
    for a,b,s,t in((4,4,1,1),(20,4,-1,1),(4,20,1,-1),(20,20,-1,-1)): x.move_to(a+5*s,b); x.line_to(a,b); x.line_to(a,b+5*t); x.stroke()
@ic('Move')
def _(x):
    x.arc(12,12,5.5,0,7); x.stroke()
    for a in range(4): x.move_to(12+4*math.cos(a*math.pi/2),12+4*math.sin(a*math.pi/2)); x.line_to(12+9.5*math.cos(a*math.pi/2),12+9.5*math.sin(a*math.pi/2)); x.stroke()
@ic('Erase')
def _(x): poly(x,[(8.5,5),(21,5),(21,19),(8.5,19),(2.5,12)]); x.stroke(); x.move_to(11.5,9.5); x.line_to(16.5,14.5); x.stroke(); x.move_to(16.5,9.5); x.line_to(11.5,14.5); x.stroke()
@ic('Key')
def _(x): rr(x,2.5,6,19,12,2.4); x.stroke(); [ (x.arc(6.5+i*3.7,10,1,0,7),x.fill()) for i in range(4)]; x.move_to(8,14.3); x.line_to(16,14.3); x.stroke()
@ic('Quality')
def _(x): 
    for y,k in((6,16),(12,8),(18,13)): x.move_to(3.5,y); x.line_to(20.5,y); x.stroke(); x.arc(k,y,2.8,0,7); x.fill()
@ic('Link')
def _(x):
    x.save(); x.translate(12,12); x.rotate(-math.pi/4); rr(x,-10.5,-3.6,10,7.2,3.6); x.stroke(); rr(x,.5,-3.6,10,7.2,3.6); x.stroke(); x.move_to(-4,0); x.line_to(4,0); x.stroke(); x.restore()
@ic('Replay')
def _(x): x.arc(12,13,7.4,-math.pi*.5,math.pi*1.2); x.stroke(); poly(x,[(12.6,1.6),(7.6,5.6),(12.6,9.6)]); x.fill()
@ic('Down')
def _(x): x.set_line_width(2.4); x.move_to(5.5,9); x.line_to(12,15.5); x.line_to(18.5,9); x.stroke()
@ic('Globe')
def _(x):
    x.arc(12,12,9,0,7); x.stroke(); x.move_to(3,12); x.line_to(21,12); x.stroke()
    x.save(); x.translate(12,12); x.scale(.45,1); x.arc(0,0,9,0,7); x.restore(); x.stroke()
@ic('Shuffle')
def _(x):
    for a,b in((7,17),(17,7)):
        x.move_to(3,a); x.line_to(6.5,a); x.curve_to(11,a,12,b,16.5,b); x.line_to(19.5,b); x.stroke()
    for y in(7,17): poly(x,[(18,y-3),(22,y),(18,y+3)]); x.fill()
@ic('Radio')
def _(x):
    rr(x,3.2,9.2,17.6,11,2.6); x.stroke(); x.move_to(6.5,8.6); x.line_to(17,3); x.stroke()
    x.new_path(); x.arc(8.4,14.7,2.4,0,7); x.stroke()
    for y in(13,16.4): x.move_to(14.4,y); x.line_to(17.8,y); x.stroke()
# l'icône du téléphone : un rond, une télé et un triangle de lecture, 128 x 128 RGBA
N=128; Q=4
s=c.ImageSurface(c.FORMAT_ARGB32,N*Q,N*Q); x=c.Context(s); x.scale(N*Q/100,N*Q/100)
x.arc(50,50,49,0,7); x.clip()
g=c.LinearGradient(12,4,88,96); g.add_color_stop_rgb(0,1,.42,.36); g.add_color_stop_rgb(.5,.93,.16,.42); g.add_color_stop_rgb(1,.45,.13,.72); x.set_source(g); x.paint()
g=c.RadialGradient(30,18,2,30,18,60); g.add_color_stop_rgba(0,1,1,1,.30); g.add_color_stop_rgba(1,1,1,1,0); x.set_source(g); x.paint()
x.set_line_cap(c.LINE_CAP_ROUND); x.set_line_join(c.LINE_JOIN_ROUND); x.set_source_rgb(1,1,1); x.set_line_width(5.2)
x.move_to(38,18); x.line_to(50,31); x.line_to(62,18); x.stroke()
rr(x,20,32,60,41,9); x.fill()
x.set_line_width(5.2); x.move_to(38,81.5); x.line_to(62,81.5); x.stroke()
g=c.LinearGradient(40,40,62,66); g.add_color_stop_rgb(0,.95,.2,.4); g.add_color_stop_rgb(1,.5,.14,.7); x.set_source(g); x.set_line_width(4); poly(x,[(44,43.5),(60,52.5),(44,61.5)]); x.fill_preserve(); x.stroke()
from PIL import Image
im=Image.frombuffer('RGBA',(N*Q,N*Q),bytes(s.get_data()),'raw','BGRA',s.get_stride(),1).resize((N,N),Image.LANCZOS)  # prémultiplié
im.save('/tmp/icon.png')
pre=im.tobytes(); px=bytearray(pre)
for i in range(0,len(px),4):
    a=px[i+3]
    if a: 
        for k in range(3): px[i+k]=min(255,px[i+k]*255//a)
def arr(b): return ','.join(map(str,b))
with open('assets.h','w') as f:
    f.write('// Fait par assets.py\n#pragma once\n#include <cstdint>\nconstexpr int kIconSize = 64;\nenum Ic { '+', '.join('Ic'+n for n in I)+', IcCount };\n')
    f.write('static const uint8_t kIcons[IcCount][64 * 64] = {\n'+',\n'.join('{'+arr(b)+'}' for b in I.values())+'};\n')
    f.write('static const uint8_t kAppIcon[128 * 128 * 4] = {'+arr(px)+'};  // RGBA droit\n')
W=Image.new('RGB',(64*len(I)//2+64,140+130),(24,27,33))
for k,b in enumerate(I.values()): W.paste((255,255,255),((k%14)*66,(k//14)*66),Image.frombytes('L',(64,64),b))
W.paste(im,(10,136),im); W.save('/tmp/sheet.png')
