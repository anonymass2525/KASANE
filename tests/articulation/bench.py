"""SILK articulation study. Native Linux DSP only. No SDK, plugin or host."""
import argparse
import csv
import hashlib
import math
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
from scipy.signal import butter, sosfilt, resample_poly

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BASE = "8f1b397ea8c7d54412211ba6faa0e2816588a14a"
BANDS = ((200,900),(900,2300),(2300,3500),(3500,8000))
RATES = (44100,48000,96000)
LENGTH = dict(s=86, sh=78, t=14, k=20)
MODES = dict(silk=0, classic=1, dryair=2, recall=3)
VOWEL = dict(a=(790,1230,2600),o=(480,831,2470),
             i=(290,2280,3000),u=(354,1320,2380),e=(510,1890,2540))


def digest(value):
    return hashlib.sha256(value).hexdigest()


def offline(work, src, label, tap=True):
    """Make a temporary native DSP probe. Instrument only the local header copy."""
    tmp = Path(work)/label
    shutil.copytree(src,tmp)
    path = tmp/'Engine.h'
    text = path.read_text()
    marker = '        Frame smooth{limit((softL+airOut)*gain),limit((softR+airOut)*gain)};'
    if tap:
        assert text.count(marker)==1
        text=text.replace('class Engine {\npublic:', '''class Engine {
public:
    float probeAir=0,probePeak=0,probeL=0,probeR=0,probeLegacy=0;''')
        text=text.replace(marker,'''        probeAir=airOut*gain;
        probePeak=std::max(std::abs((softL+airOut)*gain),std::abs((softR+airOut)*gain));
        probeL=softL*gain;probeR=softR*gain;probeLegacy=air;
'''+marker)
        path.write_text(text)
    exe=tmp/'probe'
    cmd=['g++','-std=c++17','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror']
    if tap:
        cmd.append('-DREADOUT')
    subprocess.run(cmd+['-I',str(tmp),str(HERE/'probe.cpp'),'-o',str(exe)],check=True)
    return exe


def run(exe, x, events, rate, block, mode='silk',arm=-1):
    assert np.isfinite(x).all() and np.max(abs(x))<1
    payload=np.asarray(events,dtype='<i4').tobytes()+np.asarray(x,dtype='<f4').tobytes()
    cmd=[str(exe),*map(str,(rate,block,len(events),len(x),MODES[mode],arm))]
    data=subprocess.run(cmd,input=payload,capture_output=True,check=True).stdout
    assert len(data)==28*len(x)+244
    y=np.frombuffer(data[:-244],'<f4').reshape(-1,7)
    assert np.isfinite(y).all()
    return y, data[-244:],digest(payload)


def ms(t,rate):
    return round(t*rate/1000.)


def fade(t,a,b):
    return .5-.5*np.cos(np.pi*np.clip((t-a)/(b-a),0.,1.))


def level(x,rms):
    return x*rms/np.sqrt(np.mean(x*x))


def singer(t,hz,v,variant):
    f0=hz*(1+.008*np.sin(t*.031)+.013*np.sin(t*.014))
    phase=np.cumsum(f0)*(2*np.pi/48000)+.3*variant
    x=np.zeros_like(t)
    for k in range(1,1+int(8700/hz)):
        f=k*hz
        a=1./k**.86
        for centre,width in zip((*VOWEL[v],3480,4540),(100,146,205,280,360)):
            c=centre*(.98+.065*variant)
            a/=math.hypot(1-(f/c)**2,width*f/c**2)**.84
        x+=a*np.sin(k*phase-1.21*math.atan(k/3.))
    return level(x,.096)


def stimulus(c,position,voice,rate,hold=False):
    # C, E and V in ms. A short closure precedes the stop burst.
    C=240
    E=C+LENGTH.get(c,86)
    V=E+dict(t=20,k=24).get(c,7)
    t=np.arange(48*(V+240))/48.
    rng=np.random.default_rng(170121+1000*hold+voice*41+int(position=='mid')*137+
                              list(LENGTH).index(c) if c in LENGTH else 9011+voice)
    def noise(lo,hi):
        return level(sosfilt(butter(4,[lo,hi],fs=48000,btype='bandpass',output='sos'),
                             rng.normal(size=len(t))),1.)
    f=(181,258)[voice] if hold else (155,226)[voice]
    v=('u','e')[voice] if hold else ('a','i')[voice]
    variant=(.4,1.4)[voice] if hold else voice
    x=singer(t,f,v,variant)*fade(t,V,V+13)*(1-fade(t,V+155,V+187))
    if c in LENGTH:
        if position=='mid':
            close=C-(30 if c in ('t','k') else 4)
            x+=singer(t,f*.933,'o',variant)*fade(t,22,36)*(1-fade(t,close-13,close))
        u=t-C
        length=E-C
        lo,hi=dict(s=(5350,9140),sh=(2670,5970),t=(3700,8550),k=(1770,4690))[c]
        shift=1.045 if hold else 1
        carrier=.91*noise(lo*shift,hi*shift)+.24*noise(1350,9100)
        if c in ('s','sh'):
            env=fade(u,0,6)*(1-fade(u,length-8,length))*(.91+.09*np.cos(u*.25))
            amp=.049
        else:
            env=fade(u,0,.65)*np.exp(-np.maximum(u-1,0)/(length*.35))*(1-fade(u,length-3,length))
            amp=.092
        x+=amp*carrier*env*(.83 if voice else 1.)*(.79 if hold else 1.)
    elif c=='quiet':
        x[:]=0
    elif c=='breath':
        x=(.018*noise(700,5000)+.006*noise(4000,8400))*fade(t,60,145)*(1-fade(t,360,455))
    elif c!='vowel':
        raise ValueError(c)
    if rate!=48000:
        d=math.gcd(rate,48000)
        x=resample_poly(x,rate//d,48000//d)
    return x.astype('<f4'),(C,E,V)


def score(times,rate,kind):
    C,E,V=times
    notes={'fixed':[(64,5,106)],'layer':[(48,5,77),(67,C,106)],
           'memory':[(48,5,90)],'none':[]}[kind]
    return sorted((ms(t,rate),key,vel) for key,on,amp in notes
                  for t,vel in ((on,amp),(V+190,0)))


def db(y):
    return 10*np.log10(max(1.e-16,np.mean(np.square(y,dtype=np.float64))))


def band(y,r,lo=2000,hi=9000):
    return sosfilt(butter(4,(lo,hi),fs=r,btype='bandpass',output='sos'),y,axis=0)


def start(y):
    peak=np.max(y)
    if peak<1.e-16:
        return np.nan
    return .25*int(np.argmax(y>=.25*peak))


def onset(x,r,C,E):
    # Timestamp the left edge of the 2 ms analysis window.
    a=ms(C,r)
    offsets=np.rint(np.arange(0,min(30,E-C)-2+.01,.25)*r/1000.).astype(int)
    z=x[a:ms(C+31,r)].reshape(-1,1 if x.ndim==1 else x.shape[1])
    p=np.r_[0.,np.cumsum(np.mean(np.square(z,dtype=np.float64),axis=1))]
    return start(p[offsets+ms(2,r)]-p[offsets])


def metrics(x,y,times,r):
    C,E,V=times
    def seg(a,b):
        return slice(ms(a,r),ms(b,r))
    c,v,tail=seg(C,E),seg(V+30,V+110),seg(E+4,E+16)
    full,air=y[:,:2],y[:,2]
    hf=band(full,r)
    xx=band(x,r)
    out=dict(in_ms=onset(x,r,C,E),air_ms=onset(air,r,C,E),high_ms=onset(hf,r,C,E),
             in_high_ms=onset(xx,r,C,E),in_c=db(x[c]),in_v=db(x[v]),in_h=db(xx[c]),
             c=db(full[c]),v=db(full[v]),h=db(hf[c]),air_c=db(air[c]),
             air_tail=db(air[tail]),peak=float(np.max(abs(full))),
             pre=float(y[:,3].max()),lim=int(np.sum(y[:,3]>.70)),
             clip=int(np.sum(np.max(abs(full),1)>=1)),nonfinite=int((~np.isfinite(y)).sum()))
    out.update(lag=out['air_ms']-out['in_ms'],cv=out['c']-out['v'],
               hv=out['h']-out['v'],tail=out['air_tail']-out['air_c'],
               transfer=out['h']-out['v']-out['in_h']+out['in_v'])
    for lo,hi in BANDS:
        z=band(full,r,lo,hi)
        out[f'early{lo}']=db(z[seg(V,V+30)])
        out[f'vowel{lo}']=db(z[v])
    return out


def rows(hold=False,joined=False):
    for r in ((48000,) if joined else RATES):
        for c in LENGTH:
            for pos in ['initial','mid']:
                for voice in (0,1):
                    x,t=stimulus(c,pos,voice,r,hold)
                    if joined:
                        C,E,V=t
                        x=np.r_[x[:ms(E,r)],x[ms(V,r):]]
                        t=(C,E,E)
                    for midi in ('fixed','layer'):
                        tag=f'{c}-{pos}-{voice}-{r}-{midi}'
                        yield tag,x,score(t,r,midi),t,r


def save(path,records):
    with open(path,'w',newline='') as stream:
        w=csv.DictWriter(stream,fieldnames=records[0],lineterminator='\n')
        w.writeheader()
        for row in records:
            w.writerow({k:round(float(v),7) if isinstance(v,float) else v for k,v in row.items()})


def measure(exe,folder,hold=False,joined=False):
    folder.mkdir(parents=True,exist_ok=True)
    records=[]
    for tag,x,events,t,r in rows(hold,joined):
        y,state,sha=run(exe,x,events,r,64)
        z,other,sha2=run(exe,x,events,r,511)
        assert sha==sha2 and state==other and y.tobytes()==z.tobytes(),tag
        m=metrics(x,y,t,r)
        assert np.isfinite(list(m.values())).all(),tag
        rec=dict(id=tag,input_sha=sha,output_sha=digest(y[:,:2].tobytes()),**m)
        records.append(rec)
        np.save(folder/(tag+'.npy'),y)
    assert len(records)==(32 if joined else 96)
    save(folder/'metrics.csv',records)
    for c in ('all',*LENGTH):
        sub=[a for a in records if c=='all' or a['id'].startswith(c+'-')]
        def col(k):
            return np.array([a[k] for a in sub])
        lag,tail,b=map(col,('lag','tail','transfer'))
        print(c,len(sub),'late weak hot long',*[int(v.sum()) for v in
              [lag>2,b< -6,b>6,tail> -12]],'med lag/transfer/tail',
              np.round(np.median([lag,b,tail],axis=1),3),'peak',round(max(col('peak')),3))
    return records


if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('src',type=Path)
    ap.add_argument('output',type=Path)
    args=ap.parse_args()
    assert digest((args.src/'Engine.h').read_bytes())=='424560b12f5570d8d6f184a3ebfeb934fbe9cb953e5bbdf64b1555d7a27987bd'
    with TemporaryDirectory() as work:
        measure(offline(work,args.src,'baseline'),args.output)
