# SPDX-License-Identifier: GPL-3.0-or-later
"""Render upstream CC BY-SA marks and original vector backgrounds for Pinstant."""
from pathlib import Path
import sys, io, re
import cairosvg
from PIL import Image
art=Path(sys.argv[1]);art.mkdir(exist_ok=True,parents=True)
def mark(which,w):
    svg=Path("src/branding/UZDoom "+which+".svg").read_text()
    if which=="Banner":svg=svg.replace("fill: #000","fill: #fff")
    b=cairosvg.svg2png(bytestring=svg.encode(),output_width=w,output_height=int(w*(.4 if which=="Banner" else 1)))
    im=Image.open(io.BytesIO(b)).convert("RGBA")
    return im.crop(im.getbbox())
def paste(bg,im,x,y):
    bg.paste(im,(int(x-im.width*.5),int(y-im.height*.5)),im)
def field(w,h,center):
    cx,cy=center
    lines=[]
    for k in range(14):
        r=round(h*(.12+k*.078))
        points=" ".join(f"{cx+x*r:.1f},{cy+y*r:.1f}" for x,y in [(0,-1),(.866,-.5),(.866,.5),(0,1),(-.866,.5),(-.866,-.5)])
        lines.append(f'<polygon fill="none" stroke="#2dcde9" stroke-width="{max(1,h/300):.2f}" opacity="{.28-k*.015}" points="{points}"/>')
    doc=f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}"><defs><radialGradient id="sky" cx="{cx/w}" cy="{cy/h}" r=".79"><stop stop-color="#184a66"/><stop offset=".48" stop-color="#102643"/><stop offset="1" stop-color="#090b1b"/></radialGradient></defs><rect width="100%" height="100%" fill="url(#sky)"/>{"".join(lines)}</svg>'
    return Image.open(io.BytesIO(cairosvg.svg2png(bytestring=doc.encode()))).convert("RGB")
mark("Banner",1260).save(art/"logo.png")
for name,w,h in [("icon",512,512),("cover",600,900),("card",1280,720),("hero",1920,620)]:
    x,y=(int(w*.75),h//2) if name=="hero" else (w//2,int(h*(.40 if name=="cover" else .50)))
    img=field(w,h,(x,y))
    if name=="card":paste(img,mark("Banner",1240),x,y)
    else:paste(img,mark("Flat",int(min(w,h)*.95)),x,y)
    if name=="cover":paste(img,mark("Banner",640),x,int(h*.81))
    img.save(art/(name+".png"))
