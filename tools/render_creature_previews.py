"""Rasterize production native-test PPM frames, not hardware screenshots."""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
ROOT=Path(__file__).resolve().parents[1]
def render(notes):
    notes=Path(notes);notes.mkdir(parents=True,exist_ok=True)
    font=lambda n:ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',n)
    im=Image.new('RGB',(1160,820),'#080e19');d=ImageDraw.Draw(im)
    d.text((25,16),'v1.1 / 小生物成长预览',font=font(24),fill='#d0f8ef')
    d.text((25,53),'生产绘图代码 + 模拟状态；非实机截图。每列为鱼苗/幼体、幼年、成年。',font=font(16),fill='#9dadc4')
    for row,name in enumerate(['小鱼','水母','海马','小章鱼']):
        d.text((25,110+row*170),name,font=font(20),fill='#ffd9a8')
        for col,meals in enumerate([0,10,50]):
            frame=Image.open(ROOT/f'.tools/preview/creature-{row}-{meals}.ppm').convert('RGB')
            frame=frame.crop((65,92,175,165)).resize((242,160),Image.Resampling.NEAREST)
            im.paste(frame,(150+col*320,100+row*170))
    im.save(notes/'creature-growth-preview.png')
    frames=[]
    for i in range(25):
        im=Image.new('RGB',(504,530),'#080e19');draw=ImageDraw.Draw(im)
        im.paste(Image.open(ROOT/f'.tools/preview/creatures-{i:02d}.ppm').resize((480,480),Image.Resampling.NEAREST),(12,12))
        draw.text((252,497),'小生物 · 生产绘图离线模拟',font=font(17),fill='#b4d5da',anchor='mt');frames.append(im)
    frames[0].save(notes/'creatures.gif',save_all=True,append_images=frames[1:],duration=65,loop=0)
if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('--notes-dir',default='docs/v1.1');a=p.parse_args();render(ROOT/a.notes_dir)
