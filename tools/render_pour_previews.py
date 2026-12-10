"""Composite the real UI's host raster output; text uses a desktop substitute font.
This is an offline geometry/physics preview, never a device screenshot.
"""
from pathlib import Path
import argparse
from PIL import Image,ImageDraw,ImageFont
ROOT=Path(__file__).resolve().parents[1]
def font(size):return ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',size)
def frame(name):
    base=ROOT/'.tools/preview'/name
    im=Image.open(base.with_suffix('.ppm')).convert('RGB');draw=ImageDraw.Draw(im)
    for line in base.with_suffix('.txt').read_text(encoding='utf-8').splitlines():
        x,y,size,tiny,color,center,text=line.split('\t',6)
        x,y,size,tiny,color,center=map(int,(x,y,size,tiny,color,center))
        rgb=(((color>>11)&31)*255//31,((color>>5)&63)*255//63,(color&31)*255//31)
        draw.text((x,y),text,font=font((8 if tiny else 16)*size),fill=rgb,anchor='mt' if center else 'lt')
    return im
if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--notes-dir',default='docs/pixel-pour');args=parser.parse_args()
    notes=ROOT/args.notes_dir;notes.mkdir(parents=True,exist_ok=True)
    names=[('feed-upright','颗粒瓶 · 回正'),('feed-tilted','颗粒瓶 · 持续倾倒'),('fish-upright','海水瓶 · 回正'),('fish-tilted','海水瓶 · 持续倾倒')]
    out=Image.new('RGB',(1170,625),'#080d14');d=ImageDraw.Draw(out)
    d.text((30,22),'HoloFish / 固定容器 · IMU 内容物',font=font(25),fill='#d9f7f7')
    d.text((30,61),'离线绘制预览 · 模拟姿态/成功回执 · 非实机截图，文字为近似字体',font=font(16),fill='#9baebc')
    for i,(name,label) in enumerate(names):
        im=frame(name).resize((270,480),Image.Resampling.NEAREST)
        x=25+i*285;out.paste(im,(x,103));d.text((x+135,593),label,font=font(17),fill='#c2d2db',anchor='mt')
    out.save(notes/'feeder-preview.png')

    extras=[('feed-left','实际左倾 · 颗粒出袋'),('fish-left','实际左倾 · 鱼出瓶口'),('key1-feed','KEY1 单击 · 投食'),('key1-fish','KEY1 单击 · 放鱼')]
    if all((ROOT/'.tools/preview'/n).with_suffix('.ppm').exists() for n,_ in extras):
        out=Image.new('RGB',(1170,625),'#080d14');d=ImageDraw.Draw(out)
        d.text((30,22),'HoloFish / 方向修正 · KEY1 独立单次操作',font=font(25),fill='#d9f7f7')
        d.text((30,61),'离线模拟：固定容器、真实坐标投影；KEY1 无需倾斜或 IMU 校准 · 非实机截图',font=font(16),fill='#9baebc')
        for i,(name,label) in enumerate(extras):
            im=frame(name).resize((270,480),Image.Resampling.NEAREST);x=25+i*285;out.paste(im,(x,103));d.text((x+135,593),label,font=font(17),fill='#c2d2db',anchor='mt')
        out.save(notes/'direction-key1-preview.png')

    modes=[('feed-upright','颗粒瓶 · 回正'),('feed-left','颗粒汇聚 · 倾倒流出'),('net-upright','小网兜 · 等待捞鱼'),('net-caught','长按 KEY1 · 已捞到一条')]
    if all((ROOT/'.tools/preview'/n).with_suffix('.ppm').exists() for n,_ in modes):
        out=Image.new('RGB',(1170,625),'#080d14');d=ImageDraw.Draw(out)
        d.text((30,22),'HoloFish / 连续颗粒 · KEY1单次捞鱼',font=font(25),fill='#d9f7f7')
        d.text((30,61),'生产绘图逻辑离线模拟 · 姿态/蓝牙回执为测试输入，文字为近似字体 · 非实机截图',font=font(16),fill='#9baebc')
        for i,(name,label) in enumerate(modes):
            im=frame(name).resize((270,480),Image.Resampling.NEAREST);x=25+i*285;out.paste(im,(x,103));d.text((x+135,593),label,font=font(16),fill='#c2d2db',anchor='mt')
        out.save(notes/'net-preview.png')

    tankFrames=[('tank-net-enter','小抄网入水'),('tank-net-catch','网兜接住小鱼'),('tank-net-lift','提网 · 水滴与波纹')]
    if all((ROOT/'.tools/preview'/(name+'.ppm')).exists() for name,_ in tankFrames):
        out=Image.new('RGB',(1110,500),'#080d14');d=ImageDraw.Draw(out)
        d.text((24,18),'HoloFish / 鱼缸小抄网 · 长按 KEY1 捞鱼',font=font(24),fill='#d9f7f7')
        d.text((24,58),'生产渲染离线模拟，捕获鱼为独立视觉快照，不重复删除或累计进食 · 非实机截图',font=font(15),fill='#9baebc')
        for i,(name,label) in enumerate(tankFrames):
            im=Image.open(ROOT/'.tools/preview'/(name+'.ppm')).convert('RGB').resize((336,336),Image.Resampling.NEAREST)
            x=24+i*366;out.paste(im,(x,101));d.text((x+168,457),label,font=font(18),fill='#c2d2db',anchor='mt')
        out.save(notes/'aquarium-scoop-preview.png')

    animation=[ROOT/'.tools/preview'/('tank-net-%02d.ppm'%i) for i in range(27)]
    if all(p.exists() for p in animation):
        frames=[]
        for p in animation:
            im=Image.new('RGB',(360,410),'#080d14');d=ImageDraw.Draw(im)
            im.paste(Image.open(p).convert('RGB').resize((336,336),Image.Resampling.NEAREST),(12,12))
            d.text((180,365),'小抄网捞鱼 · 离线模拟',font=font(18),fill='#c2d2db',anchor='mt')
            frames.append(im)
        frames[0].save(notes/'aquarium-scoop.gif',save_all=True,append_images=frames[1:],duration=65,loop=0)
