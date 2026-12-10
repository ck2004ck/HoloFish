"""Localhost-only UI preview with simulated responses. Never contacts a device."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import argparse,json,re,random
from urllib.parse import parse_qs,urlsplit
ROOT=Path(__file__).resolve().parents[1]
settings=dict(csrf='preview-token',generation=1,statusBarEnabled=True,showTime=True,showWifi=True,showSeconds=False,clockScaleQuarter=6,motion=dict(tilt=True,shake=True),microphone=dict(minimumThreshold=12000,noiseMultiplierTenths=70,crestRatioTenths=28,transientCooldownMs=500,loudSensitivityTenths=24,beatSensitivityTenths=15),save=dict(requestId=0,state='idle',error='none'))
status=dict(device=dict(name='我的小鱼缸',fw='1.4',bootId=12345,resetReason=1,portalStackFree=9200),uptime=7260,clock='19:26:08',perf=dict(targetFps=30,maxTargetFps=30,adaptive=False,workUs=10800,drawUs=3500,prepareUs=900,transferUs=4200,transferPermille=300,fps10=297,avgUs=8600,maxUs=14000,drop=0,dropTotal=2,heap=82000,heapMin=73000,largest=54000),wifi=dict(state='online',rssi=-52,ip='192.168.1.88',mdns=True),storage=dict(ready=True,backend='nvs'),mic=dict(ready=True,healthy=True,level=240,music=50,beat=0,peak=9200,rms=1600,noise=800,threshold=12000,bpm=0,snapCount=2,loudCount=1,clapCount=0,clipCount=0,readErrors=0,shortReads=0),events=dict(current=0,nextInMs=20000,remainingMs=0,completed=6))
network=dict(autoConnect=True,autoTimeSync=True,connected=True,ip='192.168.1.88',save='saved',saveError='none',requestId=0,configGeneration=1,ntp='synced',timeValid=True,epoch=1796633168)
fish=dict(revision=1,settingsGeneration=1,requestId=0,result=0,savePending=False,growthThresholds=[10,50,200],fish=[dict(stage=0,displayStage=0,meals=7,progress=700),dict(stage=1,displayStage=1,meals=23,progress=325),dict(stage=3,displayStage=3,meals=216,progress=1000)])
def sync_roster():
    for i,f in enumerate(fish['fish']):
        f['id']=i;f.setdefault('body',random.randrange(6));f.setdefault('fin',random.randrange(2));f.setdefault('species',0)
sync_roster()
ble=dict(state='connected',error='none',requestError='none',completedRequestId=0,activeRequestId=0,heap=dict(free=82000,largest=54000),connected=True,feederReady=True,remembered=True,autoPaused=False,peerSaveFailed=False,rssi=-44,mtu=23,hid=False,devices=[],services=[],notifications=[],scanGeneration=1)
class Handler(BaseHTTPRequestHandler):
    def send(self,body,kind='application/json; charset=utf-8',code=200):
        data=(json.dumps(body,ensure_ascii=False) if not isinstance(body,str) else body).encode('utf-8')
        self.send_response(code);self.send_header('Content-Type',kind);self.send_header('Content-Length',str(len(data)));self.send_header('Cache-Control','no-store');self.end_headers();self.wfile.write(data)
    def do_GET(self):
        path=urlsplit(self.path).path
        if path in ('/','/provision'):
            source=(ROOT/'src/web_assets.h').read_text(encoding='utf-8')
            symbol='kProvisionPage' if path=='/provision' else 'kDashboardPage'
            html=re.search(r'const char '+symbol+r'\[\].*?R"HTML\((.*?)\)HTML";',source,re.S).group(1)
            html=html.replace('<body>','<body><div style="padding:8px;text-align:center;background:#111;border-bottom:1px dashed #ccc">离线模拟预览 · 不连接实际设备</div>')
            return self.send(html,'text/html; charset=utf-8')
        if path=='/api/dashboard':return self.send(dict(status=status,fish=fish,settings=settings,network=network,appliedGeneration=settings['generation']))
        if path=='/api/fish':return self.send(fish)
        if path=='/api/settings':return self.send(settings)
        if path=='/api/network/status':return self.send(network)
        if path=='/api/provision/status':return self.send(dict(protocol=1,bootId=12345,requestId=7,activeRequestId=7,configGeneration=7,online=True,ip='192.168.1.88',network='online',save='saved',ap=True,apRemainingMs=300000,connectPending=False,connectFailed=False))
        if path=='/api/networks':return self.send(dict(state='ready',networks=[dict(ssidHex='家庭 WiFi'.encode().hex(),rssi=-42,secure=True),dict(ssidHex='小鱼缸测试网'.encode().hex(),rssi=-60,secure=True)]))
        if path=='/api/ble/status':return self.send(ble)
        self.send(dict(error='not_found'),code=404)
    def do_POST(self):
        if self.headers.get('X-HF-CSRF')!='preview-token':return self.send(dict(error='csrf_failed'),code=403)
        fields={k:v[0] for k,v in parse_qs(self.rfile.read(int(self.headers.get('Content-Length',0))).decode(),keep_blank_values=True).items()}
        if self.path.startswith('/api/ble/'):
            rid=ble['completedRequestId']+1
            if self.path.endswith(('/forget','/disconnect')):ble.update(state='idle',connected=False,feederReady=False,autoPaused=True)
            if self.path.endswith('/forget'):ble['remembered']=False
            if self.path.endswith('/scan'):ble.update(autoPaused=False,state='idle',scanGeneration=ble['scanGeneration']+1)
            ble.update(completedRequestId=rid,requestError='none')
            return self.send(dict(requestId=rid),code=202)
        if self.path=='/api/fish/change':
            rid=int(fields['requestId'])
            if fish['requestId']==rid:return self.send(dict(accepted=True))
            if int(fields['bootId'])!=12345 or int(fields['revision'])!=fish['revision'] or int(fields['settingsGeneration'])!=settings['generation']:return self.send(dict(error='stale_roster'),code=409)
            result=1
            if fields['action']=='add':
                if len(fish['fish'])>=17:result=3
                else:fish['fish'].append(dict(species=random.choices([0,1,2,3],[70,10,10,10])[0],stage=0,displayStage=0,meals=0,progress=0))
            else:
                i=int(fields['index'])
                if i>=len(fish['fish']):result=4
                else:fish['fish'].pop(i)
            if result==1:fish['revision']+=1
            fish.update(requestId=rid,result=result);sync_roster()
            return self.send(dict(accepted=True),code=202)
        if self.path=='/api/settings':
            settings['generation']+=1;rid=settings['generation'];settings['save']=dict(requestId=rid,state='saved',error='none')
            settings['clockScaleQuarter']=int(fields['clockScaleQuarter']);settings['showTime']=fields['showTime']=='1';settings['showSeconds']=fields['showSeconds']=='1';settings['showWifi']=fields['showWifi']=='1';settings['statusBarEnabled']=settings['showTime'] or settings['showWifi'];settings['motion']=dict(tilt=fields['tilt']=='1',shake=fields['shake']=='1')
            fish['settingsGeneration']=settings['generation']
            for k in settings['microphone']:settings['microphone'][k]=int(fields['mic'+k[0].upper()+k[1:]])
            return self.send(dict(requestId=rid),code=202)
        if self.path=='/api/provision/complete':return self.send(dict(state='closing',closeAfterMs=3000))
        if self.path=='/api/wifi/connect':network.update(requestId=7,configGeneration=7)
        self.send(dict(protocol=1,bootId=12345,requestId=7),code=202)
if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--port',type=int,default=18764);args=parser.parse_args()
    print('SIMULATION ONLY: http://127.0.0.1:'+str(args.port),flush=True)
    ThreadingHTTPServer(('127.0.0.1',args.port),Handler).serve_forever()
