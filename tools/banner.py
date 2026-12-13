# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# docs/banner.png from the real layout: build tools/banner_dump.cpp (with src/f54_most.cpp, f54_hud.cpp,
# acquisition_session.cpp, guidance_model.cpp), then: banner_dump > hud.txt; python3 tools/banner.py hud.txt docs/banner.png
# Needs Pillow; the fonts are macOS system fonts.
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageChops
W,H,SS=1280,640,2
w,h=W*SS,H*SS
COL={3:(92,96,102),4:(244,246,250),5:(255,160,40)}
def font(size,bold=False):
    for path,idx in (("/System/Library/Fonts/HelveticaNeue.ttc",1 if bold else 0),("/System/Library/Fonts/Helvetica.ttc",1 if bold else 0)):
        try: return ImageFont.truetype(path,size*SS,index=idx)
        except Exception: pass
    return ImageFont.load_default()
# background: night, a faint horizon glow and road lines
bg=Image.new("RGB",(w,h),(6,8,12)); d=ImageDraw.Draw(bg)
for y in range(h):
    t=y/h; g=max(0,1-abs(t-0.47)/0.33)
    d.line([(0,y),(w,y)],fill=(int(6+18*g),int(8+24*g),int(12+38*g)))
road=Image.new("RGB",(w,h),(0,0,0)); rd=ImageDraw.Draw(road)
vx,vy=w*0.5,h*0.47
for dx,width,c in ((-0.62,5,(60,66,78)),(0.62,5,(60,66,78))):
    rd.line([(vx,vy),(vx+dx*w*1.3,h)],fill=c,width=width*SS)
bg=ImageChops.add(bg,road.filter(ImageFilter.GaussianBlur(5*SS)))
# the HUD layer
hud=Image.new("RGB",(w,h),(0,0,0)); hd=ImageDraw.Draw(hud)
K=4.0*SS                      # one HUD pixel
ox,oy=w*0.5-40*SS,h*0.345     # top left of the picture area
col=COL[4]
for line in open(sys.argv[1]):
    p=line.split()
    if p[0]=="C": col=COL[int(p[3])]
    else:
        v=list(map(int,p[1:])); pts=[(ox+v[i]*K,oy+v[i+1]*K) for i in range(0,len(v),2)]
        hd.polygon(pts,fill=col)
# the car's own part: speed left of the picture
f_speed=font(150,True); f_unit=font(38)
sx=ox-300*SS; base=oy+72*K
hd.text((sx,base),"87",font=f_speed,fill=COL[4],anchor="ls")
sw=hd.textlength("87",font=f_speed)
hd.text((sx+sw+10*SS,base),"km/h",font=f_unit,fill=(200,204,210),anchor="ls")
glow=hud.filter(ImageFilter.GaussianBlur(14*SS)).point(lambda v:int(v*0.55))
img=ImageChops.add(ImageChops.add(bg,glow),hud.filter(ImageFilter.GaussianBlur(0.6*SS)))
d=ImageDraw.Draw(img)
d.text((64*SS,56*SS),"EntryNav2 HUD screens",font=font(54,True),fill=(244,246,250))
d.text((66*SS,126*SS),"Gear, revs, drive mode and indicators on the factory head-up display",font=font(25),fill=(150,158,170))
d.text((66*SS,(H-50)*SS),"BMW EntryNav2  ·  drawn by the head unit over MOST  ·  switches in iDrive",font=font(20),fill=(110,118,130))
img.resize((W,H),Image.LANCZOS).save(sys.argv[2],optimize=True)
