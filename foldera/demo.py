"""Original procedurally drawn example assets, created only on request."""
import math
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont,ImageFilter


def create_demo(destination):
    base=Path(destination)
    if (base/".demo-created").exists():return base
    base.mkdir(parents=True,exist_ok=True)
    def font(size,serif=False,bold=False):
        candidates=["georgiab.ttf" if bold else "georgia.ttf"] if serif else ["segoeuib.ttf" if bold else "segoeui.ttf","arial.ttf"]
        for candidate in candidates:
            try:return ImageFont.truetype("C:/Windows/Fonts/"+candidate,size)
            except OSError:pass
        return ImageFont.load_default()
    palettes=[("#c1aeec","#48346d","#f4ecdc"),("#e7c6a3","#8b4b34","#fff3d8"),("#8db4a2","#244a3d","#e8f0d4"),("#859cca","#242c62","#edf3fc"),("#d97965","#6e2c3b","#ffdec5"),("#c6c598","#4d5438","#fffde4")]
    titles=["FORM / FIELD","Quiet objects","Soft structure","BEYOND BLUE","CHROMA 05","BOTANIC","Studio notes","Visual rhythm","ORBITAL","A new perspective","Tactile studies","LESS / MORE","Light & space","Natural order","SUNDAY STUDIO","The shape of calm","Future archive","Common ground"]
    folders=["01_Posters","02_Branding","03_Materials","04_Visual_Studies"]
    for i,title in enumerate(titles):
        folder=base/folders[(i//5)%4];folder.mkdir(exist_ok=True)
        width,height=(720,900) if i%3!=1 else (900,720)
        bg,dark,cream=palettes[i%len(palettes)]
        im=Image.new("RGB",(width,height),bg)
        draw=ImageDraw.Draw(im)
        if i%6==0:
            draw.rectangle((45,45,width-45,height-45),outline=dark,width=2)
            for n in range(9):
                margin=n*19
                draw.rounded_rectangle((110+margin,180+margin,width-110-margin,height-220-margin),radius=max(12,150-n*15),outline=dark,width=5)
            draw.text((64,65),"EXPERIMENTAL SERIES   /   2026",font=font(17),fill=dark)
            draw.text((60,height-155),"FORM",font=font(102,bold=True),fill=dark)
            draw.text((65,height-56),"VOLUME 01                                      STUDIO ARCHIVE",font=font(14),fill=dark)
        elif i%6==1:
            draw.rectangle((0,0,width,height),fill=cream)
            draw.ellipse((width*.15,height*.18,width*.82,height*.85),fill=bg)
            draw.rounded_rectangle((width*.32,height*.30,width*.68,height*.77),radius=70,fill=dark)
            draw.ellipse((width*.39,height*.23,width*.61,height*.43),fill=dark)
            draw.ellipse((width*.40,height*.24,width*.60,height*.42),fill=cream)
            draw.text((40,32),"quiet\nobjects.",font=font(66,serif=True),fill=dark,spacing=0)
            draw.text((40,height-52),"A COLLECTION OF EVERYDAY FORMS     /     02",font=font(16),fill=dark)
        elif i%6==2:
            draw.rectangle((0,0,width,height),fill=dark)
            for n in range(8):
                x=60+n*76
                draw.rounded_rectangle((x,145,x+105,height-170),radius=52,fill=bg if n%2 else cream)
            draw.text((42,37),"SOFT",font=font(76,bold=True),fill=cream)
            draw.text((42,height-120),"STRUCTURE",font=font(60,bold=True),fill=cream)
            draw.text((45,height-42),"REPETITION   /   BALANCE   /   MODULARITY",font=font(14),fill=bg)
        elif i%6==3:
            draw.rectangle((0,0,width,height),fill=dark)
            layer=Image.new("RGB",(width,height),dark)
            ld=ImageDraw.Draw(layer)
            ld.ellipse((20,80,width-20,height-180),fill=bg)
            ld.ellipse((width*.25,height*.25,width*.8,height*.7),fill=cream)
            layer=layer.filter(ImageFilter.GaussianBlur(55))
            im=layer;draw=ImageDraw.Draw(im)
            draw.text((45,38),"BEYOND",font=font(76),fill=cream)
            draw.text((40,height-190),"BLUE",font=font(128,serif=True),fill=cream)
            draw.line((45,height-60,width-45,height-60),fill=cream,width=1)
            draw.text((45,height-45),"A STUDY IN LIGHT                              NO. 04",font=font(15),fill=cream)
        elif i%6==4:
            draw.rectangle((0,0,width,height),fill=cream)
            for y in range(4):
                for x in range(3):
                    left=40+x*(width-80)/3;top=160+y*(height-300)/4
                    fill=[bg,dark,"#e8b84b"][((x+y+i)%3)]
                    draw.pieslice((left,top,left+170,top+170),x*90,x*90+270,fill=fill)
            draw.text((40,32),"CHROMA",font=font(65,bold=True),fill=dark)
            draw.text((43,height-70),"COLOR & GEOMETRY             2026 / 05",font=font(19),fill=dark)
        else:
            draw.rectangle((0,0,width,height),fill=bg)
            for n in range(7):
                x=width/2+math.cos(n*.9)*160;y=height/2+math.sin(n*.9)*180
                draw.ellipse((x-90,y-200,x+90,y+80),fill=dark if n%2 else cream)
            draw.text((40,30),"BOTANIC",font=font(76,serif=True),fill=dark)
            draw.text((40,height-80),"NATURAL ORDER\nDESIGN NOTES / VOL.06",font=font(17),fill=dark)
        # Give each card an honest file name; all imagery is generated by this module.
        filename=f"{i+1:02d}_{title.replace('/','-').replace('&','and').replace(' ','_')}.png"
        im.save(folder/filename)
    vector=base/"04_Visual_Studies";vector.mkdir(exist_ok=True)
    (vector/"19_Orbit_symbol.svg").write_text('<svg xmlns="http://www.w3.org/2000/svg" width="800" height="650" viewBox="0 0 800 650"><rect width="800" height="650" fill="#d7d4e9"/><g fill="none" stroke="#635087" stroke-width="14"><ellipse cx="400" cy="310" rx="250" ry="100"/><ellipse cx="400" cy="310" rx="250" ry="100" transform="rotate(60 400 310)"/><ellipse cx="400" cy="310" rx="250" ry="100" transform="rotate(120 400 310)"/></g><circle cx="400" cy="310" r="28" fill="#635087"/><text x="65" y="590" font-family="sans-serif" font-size="30" fill="#635087">ORBITAL / VECTOR STUDY</text></svg>',encoding="utf-8")
    (base/".demo-created").write_text("1",encoding="ascii")
    return base
