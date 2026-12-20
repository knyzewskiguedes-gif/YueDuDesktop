from pathlib import Path
from PIL import Image,ImageDraw,ImageFont,ImageFilter
import io,struct,math
root=Path(__file__).resolve().parent
N=1024
im=Image.new('RGBA',(N,N));d=ImageDraw.Draw(im)
d.rounded_rectangle((0,0,N-1,N-1),radius=174,fill='#4c4c4c')
mask=im.getchannel('A')
def curve(a,b,c,e):
    return [((1-t)**3*a[0]+3*(1-t)**2*t*b[0]+3*(1-t)*t*t*c[0]+t**3*e[0],(1-t)**3*a[1]+3*(1-t)**2*t*b[1]+3*(1-t)*t*t*c[1]+t**3*e[1]) for t in [i/100 for i in range(101)]]
book=curve((0,570),(260,548),(475,550),(506,636))+[(506,1024),(0,1024)]
d.polygon(book,fill='#f4f4f4')
book=curve((518,636),(550,550),(800,548),(1024,570))+[(1024,1024),(518,1024)]
d.polygon(book,fill='#ffffff')
d.polygon([(678,575),(846,569),(846,850),(762,810),(678,850)],fill='#ff565d')
cn=ImageFont.truetype('C:/Windows/Fonts/simsun.ttc',310)
d.text((512,100),'阅读',font=cn,fill='white',anchor='mt',stroke_width=1)
latin=ImageFont.truetype('C:/Windows/Fonts/arial.ttf',102)
d.text((220,435),'Read',font=latin,fill='#eeeeee')
d.rounded_rectangle((573,442,757,531),radius=9,fill='#ff565d')
d.text((665,482),'3.0',font=ImageFont.truetype('C:/Windows/Fonts/arial.ttf',80),fill='white',anchor='mm')
im.putalpha(mask)
im.save(root/'legado-hires.png')
# Rasterize each ICO entry from the high resolution drawing independently.
entries=[]
for size in (16,24,32,48,64,128,256):
    image=im.resize((size,size),Image.Resampling.LANCZOS)
    if size<=24:
        # Text is replaced with a crisp book mark at taskbar sizes.
        image=Image.new('RGBA',(size,size));g=ImageDraw.Draw(image)
        g.rounded_rectangle((0,0,size-1,size-1),radius=max(2,size//5),fill='#4c4c4c')
        g.rounded_rectangle((2,size//3,size-3,size-3),radius=1,fill='#ffffff')
        g.line((size//2,size//3,size//2,size-3),fill='#c2c2c2',width=1)
        g.rectangle((size*2//3,size//3,size*2//3+max(1,size//8),size*3//4),fill='#ff565d')
    output=io.BytesIO();image.save(output,format='PNG');entries.append((size,output.getvalue()))
offset=6+len(entries)*16
with (root/'legado.ico').open('wb') as f:
    f.write(struct.pack('<HHH',0,1,len(entries)))
    for size,data in entries:
        f.write(struct.pack('<BBBBHHII',size%256,size%256,0,0,1,32,len(data),offset));offset+=len(data)
    for _,data in entries:f.write(data)
