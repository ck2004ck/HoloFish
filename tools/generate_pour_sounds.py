"""Deterministic short PCM effects, generated once; no network or recorded assets."""
from pathlib import Path
import math,random,struct,wave
ROOT=Path(__file__).resolve().parents[1]
RATE=16000

def sounds():
    pop=[];click=[];rng=random.Random(9137)
    phase=0.0
    for i in range(1200):
        t=i/RATE;phase+=2*math.pi*(390+1180*math.exp(-t/0.017))/RATE
        attack=min(1,t/0.0015);envelope=attack*math.exp(-t/0.016)*(1-t/0.075)
        sample=(math.sin(phase)+0.13*math.sin(phase*2.03)+rng.uniform(-1,1)*math.exp(-t/0.002)*0.20)*envelope
        pop.append(round(sample*17500))
    for i in range(320):
        t=i/RATE;envelope=min(1,t/0.0003)*math.exp(-t/0.0035)*(1-t/0.020)
        sample=(rng.uniform(-1,1)*0.72+math.sin(2*math.pi*2450*t)*0.28)*envelope
        click.append(round(sample*18500))
    return pop,click

def generate():
    pop,click=sounds();text='#pragma once\n#include <stdint.h>\n\nnamespace pour_audio {\nconstexpr unsigned kSampleRate=16000;\n'
    for name,values in [('kPop',pop),('kClick',click)]:
        text+='static const int16_t '+name+'['+str(len(values))+'] = {\n'
        for i in range(0,len(values),20):text+='    '+','.join(map(str,values[i:i+20]))+',\n'
        text+='};\n'
    text+='}  // namespace pour_audio\n';return text
if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('--check',action='store_true');args=p.parse_args()
    target=ROOT/'feeder/src/pour_sounds.h'
    if args.check:
        assert target.read_text(encoding='utf-8')==generate(),'Stale generated PCM';print('PCM source matches generator')
    else:
        target.write_text(generate(),encoding='utf-8')
        pop,click=sounds();samples=[]
        for clip,interval in [(pop,.95)]*3+[(click,.65)]*5:samples+=clip+[0]*(round(RATE*interval)-len(clip))
        out=ROOT/'docs/pixel-pour/sound-preview.wav'
        with wave.open(str(out),'wb') as w:w.setnchannels(1);w.setsampwidth(2);w.setframerate(RATE);w.writeframes(struct.pack('<'+'h'*len(samples),*samples))
        print('Generated feeder PCM and offline sound preview')
