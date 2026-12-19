"""Create the Windows icon sizes from the selected app artwork."""
from PIL import Image
from pathlib import Path
base=Path(__file__).resolve().parents[1]
with Image.open(base/'assets/app-icon.png') as source:
    image=source.convert('RGBA')
    side=max(image.size)
    canvas=Image.new('RGBA',(side,side),(0,0,0,0))
    canvas.alpha_composite(image,((side-image.width)//2,(side-image.height)//2))
    canvas.save(base/'assets/foldera.ico',sizes=[(16,16),(24,24),(32,32),(48,48),(64,64),(128,128),(256,256)])
