"""Offline style preview matching feeder_ui geometry; not a hardware screenshot."""
import math
import re
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
HEADER = (ROOT / 'feeder/src/feeder_ui.h').read_text(encoding='utf-8')
COLORS = {}
for name, number in re.findall(r'(k\w+)\s*=\s*(0x[0-9a-fA-F]+)', HEADER):
    n = int(number, 16)
    COLORS[name] = ((n >> 11) * 255 // 31, ((n >> 5) & 63) * 255 // 63, (n & 31) * 255 // 31)
FONT = 'C:/Windows/Fonts/msyh.ttc'
def font(size): return ImageFont.truetype(FONT, size)
def ease(t):
    t = max(0, min(1, t))
    return t*t*(3-2*t)
def angle(t):
    if t < 180: return -8*ease(t/180)
    if t < 430: return -8+126*ease((t-180)/250)
    if t < 1040: return 118
    return 118*(1-ease((t-1040)/420))
def color(name): return COLORS[name]
def centered(d, text, y, size, name):
    f = font(size)
    box = d.textbbox((0,0), text, font=f)
    d.text(((135-(box[2]-box[0]))/2,y-box[1]), text, font=f, fill=color(name))
def make_bag(feed):
    image = Image.new('RGBA',(76,88))
    d=ImageDraw.Draw(image)
    d.rounded_rectangle((12,18,63,77),9,fill=color('kOrangeDark' if feed else 'kBlueDark'))
    d.rounded_rectangle((10,15,61,74),9,fill=color('kOrange' if feed else 'kBlue'))
    d.rounded_rectangle((14,20,20,66),3,fill=color('kOrangeLight' if feed else 'kAqua'))
    d.rounded_rectangle((8,10,63,21),4,fill=color('kOrangeLight' if feed else 'kAqua'))
    d.line((14,15,57,15),fill=color('kOrangeDark' if feed else 'kBlueDark'))
    d.rounded_rectangle((23,28,53,57),6,fill=color('kCream'))
    for x in (32,45): d.ellipse((x-2,37,x+2,41),fill=color('kBg'))
    for x in (28,49): d.ellipse((x-2,42,x+2,46),fill=color('kCoral'))
    d.line((35,46,38,49,42,46),fill=color('kOrangeDark'))
    f=font(8);text='FOOD' if feed else 'FISH';box=d.textbbox((0,0),text,font=f)
    d.text((37-(box[2]-box[0])/2,61),text,font=f,fill=color('kOrangeDark' if feed else 'kBlueDark'))
    return image

def screen(feed, elapsed=None):
    im=Image.new('RGBA',(135,240),color('kBg')); d=ImageDraw.Draw(im)
    for y in range(25,210):
        a=(y-25)/185
        d.line((0,y,134,y),fill=(int(6+4*a),int(20+10*a),int(33+14*a)))
    d.line((8,27,127,27),fill=color('kLine'));d.line((8,208,127,208),fill=color('kLine'))
    d.ellipse((6,9,12,15),fill=color('kAqua'))
    d.text((17,6),'HoloFish',font=font(8),fill=color('kMuted'))
    d.rounded_rectangle((106,8,126,17),2,outline=color('kInk'));d.rectangle((108,10,120,15),fill=color('kInk'))
    d.rectangle((127,11,129,14),fill=color('kInk'))
    pouring=elapsed is not None
    centered(d,('投喂中' if feed else '放鱼中') if pouring else ('喂食' if feed else '放鱼'),36,30,'kOrangeLight' if feed else 'kAqua')
    centered(d,'已发送 1 次' if pouring else ('FEED MODE' if feed else 'FISH MODE'),72,12,'kMuted')
    mix=(ease(elapsed/430) if elapsed<430 else 1 if elapsed<1040 else 1-ease((elapsed-1040)/420)) if pouring else 0
    cx=135*(.5-.06*mix);cy=240*.51
    roll=angle(elapsed) if pouring else 0
    if pouring and 430<=elapsed<1040: roll+=2*math.sin(elapsed*.045)
    lift=-3*math.sin(ease(elapsed/430)*math.pi) if pouring else 0
    d.ellipse((36,178,98,186),fill=color('kShadow'))
    layer=Image.new('RGBA',im.size)
    layer.alpha_composite(make_bag(feed),(round(cx-38),round(cy+lift-44)))
    layer=layer.rotate(-roll,resample=Image.Resampling.NEAREST,center=(cx,cy+lift))
    im=Image.alpha_composite(im,layer);d=ImageDraw.Draw(im)
    if pouring:
        for i in range(7):
            birth=420+i*76
            if not birth<=elapsed<birth+420: continue
            t=(elapsed-birth)/420;a=angle(birth)*math.pi/180
            x=cx-math.cos(a)+28*math.sin(a)+(13 if i&1 else -9)*t+5*math.sin(t*5+i)
            y=cy+lift-math.sin(a)-28*math.cos(a)+18*t+50*t*t
            if y>240*.77: continue
            if feed:
                d.ellipse((x-2,y-2,x+2,y+2),fill=color('kOrangeLight' if i&1 else 'kOrange'))
                d.point((x-1,y-1),fill=color('kCream'))
            else:
                c=color(['kOrange','kCoral','kAqua'][i%3]);direction=-1 if math.sin(t*9+i)<0 else 1
                d.polygon([(x-direction*4,y),(x-direction*9,y-3),(x-direction*9,y+3)],fill=c)
                d.ellipse((x-5,y-3,x+5,y+3),fill=c)
                d.point((x+direction*2,y-1),fill=color('kBg'))
                d.ellipse((x-9,y-9,x-5,y-5),outline=color('kBubble'))
    else:
        d.ellipse((24,100,30,106),outline=color('kBubble'));d.ellipse((105,135,113,143),outline=color('kBubble'))
    centered(d,('单次投喂' if feed else '小鱼入缸') if pouring else '已连接',194,14,'kAqua')
    if pouring:
        d.line((17,214,118,214),fill=color('kLine'),width=3)
        d.line((17,214,17+101*elapsed/1460,214),fill=color('kOrange' if feed else 'kAqua'),width=3)
    centered(d,'B 切换模式' if pouring else 'A 执行  B 切换',224 if pouring else 218,12,'kMuted')
    return im.convert('RGB')

def main():
    out=ROOT/'docs/color-growth';out.mkdir(parents=True,exist_ok=True)
    montage=Image.new('RGB',(1224,622),(240,244,246));d=ImageDraw.Draw(montage)
    d.text((28,20),'彩色喂食器 · 离线样式预览',font=font(26),fill=(20,51,66))
    for i,(feed,t,label) in enumerate([(True,None,'喂食待机'),(True,720,'橙黄饲料袋倾倒'),(False,None,'放鱼待机'),(False,850,'青蓝小鱼袋倾倒')]):
        x=28+i*300
        montage.paste(screen(feed,t).resize((270,480),Image.Resampling.NEAREST),(x,76))
        d.text((x,566),label,font=font(18),fill=(20,51,66))
    d.text((28,599),'按固件配色及几何绘制的示意图；不是实机屏幕截图。',font=font(13),fill=(90,110,120))
    montage.save(out/'feeder-preview.png')
    frames=[screen(True,t).resize((270,480),Image.Resampling.NEAREST) for t in range(0,1461,40)]
    frames[0].save(out/'feeder-pour-demo.gif',save_all=True,append_images=frames[1:],duration=40,loop=0)
    print(out/'feeder-preview.png')

if __name__=='__main__': main()
