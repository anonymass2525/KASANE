"""Linux DSP-only trace. Neither SDK nor host is used."""
import argparse
import concurrent.futures
import csv
from pathlib import Path
import shutil
import subprocess
import tempfile
import numpy as np

from stimuli import b, suite, FROZEN, ROOT

# First seven columns match the R01 probe. The gate and the transition into
# the following note are resolved sample by sample, not inferred from a block.
L,R,AIR,PEAK,SOFTL,SOFTR,SHARED,RAW,SLOW,LEVEL,TARGET,HOLD,DEPTH,GATE,OPEN,PRE,RECOVER,ENV = range(18)


def patch(s, old, new):
    if s.count(old)!=1:
        raise ValueError(old)
    return s.replace(old,new)


def instrument(src, work):
    path = Path(work)/'src'
    shutil.copytree(src,path)
    engine = (src/'Engine.h').read_text()
    engine = patch(engine,'class Engine {\npublic:', '''class Engine {
public:
    float trace[18]{};
    float rawRead=0,slowRead=0,levelRead=0,targetRead=0;''')
    engine = patch(engine,'        air+=(targetAir>', '''        rawRead=root(fastHi);slowRead=root(hi);
        levelRead=level;targetRead=targetAir;
        air+=(targetAir>''')
    # Replace the final multiply by a named temporary and perform it once.
    begin = engine.index('        float airOut=')
    stop = engine.index('        Frame smooth',begin)
    expr = engine[begin:stop].strip()
    assert expr.endswith('*articulation.gain();')
    env = expr.split('=')[1].split('*open*')[0]
    first = expr.replace('float airOut=', 'float beforeGate=').replace('*articulation.gain();',';')
    engine = engine[:begin]+'        '+first+'''
        float gate=articulation.gain();
        float airOut=beforeGate*gate;
        trace[2]=airOut*gain;
        trace[3]=std::max(std::abs((softL+airOut)*gain),std::abs((softR+airOut)*gain));
        trace[4]=softL*gain;trace[5]=softR*gain;trace[6]=air;
        trace[7]=rawRead;trace[8]=slowRead;trace[9]=levelRead;trace[10]=targetRead;
        trace[11]=float(articulation.hold);trace[12]=float(articulation.depth);
        trace[13]=gate;trace[14]=open;trace[15]=beforeGate*gain;
        trace[16]=rawRead*rawRead>.60f*slowRead*slowRead?1.f:0.f;
        trace[17]='''+env+''';
''' + engine[stop:]
    (path/'Engine.h').write_text(engine)
    code=(b.HERE/'probe.cpp').read_text()
    code=patch(code,'struct Sample {float l,r,air,pre,softL,softR,legacyAir;};',
               'struct Sample {float l,r,rest[16];};')
    code=code[:code.index('#ifdef READOUT')]+'''            std::memcpy(out[i].rest,e.trace+2,16*sizeof(float));
''' +code[code.index('#endif')+6:]
    (path/'read.cpp').write_text(code)
    exe=path/'read'
    subprocess.run(['g++','-std=c++17','-O2','-ffp-contract=off','-Wall','-Wextra','-Werror',
                    str(path/'read.cpp'),'-o',str(exe)],check=True)
    return exe


def render(exe, x, ev, rate, block):
    data=np.array(ev,'<i4').tobytes()+x.astype('<f4').tobytes()
    cmd=[str(exe),*map(str,(rate,block,len(ev),len(x),0,-1))]
    buf=subprocess.run(cmd,input=data,capture_output=True,check=True).stdout
    assert len(buf)==len(x)*72+244
    y=np.frombuffer(buf[:-244],'<f4').reshape(-1,18)
    assert np.isfinite(y).all()
    return y,buf[-244:],b.digest(data)


def t20(x,r,C,E):
    part=x[b.ms(C,r):b.ms(min(C+20,E),r)]
    power=np.square(part,dtype=np.float64)
    if power.ndim>1:
        power=power.mean(1)
    e=np.cumsum(power)
    assert e[-1]>1.e-18
    return np.searchsorted(e,.2*e[-1])*1000./r


def measure(tag,x,t,r,y,prefix,null):
    C,E,V=t
    start,stop=b.ms(C,r),b.ms(E,r)
    consonant=slice(start,stop)
    data=b.metrics(x,y,t,r)
    # For a second attack, subtract the identical-MIDI prefix with no second C.
    z=y.astype('d')
    src=x.astype('d')
    if null is not None:
        assert y[:start].tobytes()==null[:start].tobytes()
        z-=null
        src-=prefix
    onset=lambda a:b.onset(a,r,C,E)
    second=z[:,AIR]
    signal=src[consonant]
    first=np.nonzero(abs(signal)>=np.max(abs(signal))*.01)[0][0]
    source=onset(src)
    air=onset(second)
    data.update(label_ms=C,input_1pct=first*1000./r,wave_ms=source,response_ms=air,
                delay=air-source,input_t20=t20(src,r,C,E),air_t20=t20(second,r,C,E),
                high_response=onset(b.band(z[:,:2],r)),response_db=b.db(second[consonant]))
    for col,key in ((RAW,'raw'),(SLOW,'slow'),(LEVEL,'level'),(TARGET,'target'),
                    (SHARED,'shared'),(PRE,'pre_gate'),(ENV,'envelope'),(OPEN,'open')):
        val=onset(z[:,col])
        data[key]=float(val) if np.isfinite(val) else None
    section=slice(start,start+b.ms(8,r))
    fast=np.where(y[section,RECOVER]>0)[0]
    j=start+int(fast[0]) if len(fast) else None
    at=start+b.ms(source,r)
    idx=np.flatnonzero((y[section,HOLD]==0)&(y[section,GATE]<.9999)&(y[section,RECOVER]>0))
    data.update(hold_at_C=int(y[start,HOLD]),depth_at_C=int(y[start,DEPTH]),
                recover_ms=None if j is None else (j-start)*1000./r,
                hold_at_return=None if j is None else int(y[j,HOLD]),
                depth_at_return=None if j is None else int(y[j,DEPTH]),
                gain_at_return=None if j is None else float(y[j,GATE]),
                residual_ms=len(idx)*1000./r,
                hold_at_wave=int(y[at,HOLD]),depth_at_wave=int(y[at,DEPTH]),
                gain_at_wave=float(y[at,GATE]),gate_shift=air-data['pre_gate'],
                gate_loss_6ms=b.db(y[start:start+b.ms(6,r),PRE])-b.db(y[start:start+b.ms(6,r),AIR]))
    mix=(y[:,4:6]+y[:,2:3]).astype('f')
    assert mix.tobytes()==y[:,:2].tobytes(),tag
    # Level-only sham and within-pair energy matching must not move either mark.
    for scale in (.5,2.):
        assert onset(second*scale)==air and t20(second*scale,r,C,E)==data['air_t20']
    for lo,hi in ((0,0),*b.BANDS):
        wave=y[:,:2] if lo==0 else b.band(y[:,:2],r,lo,hi)
        for name,a,bound in [('head',0,40),('body',40,110)]:
            data[name+str(lo)]=b.db(wave[b.ms(V+a,r):b.ms(V+bound,r)])
    return data


def one(exe,folder,case):
    tag,x,ev,t,r,prefix=case
    y,state,sha=render(exe,x,ev,r,64)
    other,s,check=render(exe,x,ev,r,511)
    assert sha==check and state==s and y.tobytes()==other.tobytes(),tag
    null=None
    if prefix is not None:
        null,_,_=render(exe,prefix,ev,r,64)
        np.save(folder/(tag+'_null.npy'),null[:,AIR])
    data=measure(tag,x,t,r,y,prefix,null)
    assert all(v is None or np.isfinite(v) for v in data.values()),tag
    np.save(folder/(tag+'.npy'),y)
    return dict(id=tag,input_sha=sha,stereo_sha=b.digest(y[:,:2].tobytes()),
                bank_sha=b.digest(state),**data)


def study(src,out,groups):
    with tempfile.TemporaryDirectory() as work, concurrent.futures.ThreadPoolExecutor(4) as pool:
        exe=instrument(src,work)
        for group in groups:
            folder=out/group
            folder.mkdir(exist_ok=True,parents=True)
            rows=list(pool.map(lambda case:one(exe,folder,case),suite(group)))
            b.save(folder/'trace.csv',rows)
            report(group,rows)


def read(folder):
    with open(folder/'trace.csv') as f:
        return [{k:(v if k in ('id','input_sha','stereo_sha','bank_sha') else
                    float(v) if v else None) for k,v in row.items()} for row in csv.DictReader(f)]


def report(group,records):
    for cat in ('all', 'initial','mid','same','cross','2','6','10','20'):
        part=[d for d in records if cat=='all' or cat in d['id'].split('-')]
        if not part:
            continue
        def vec(k):
            return np.array([a[k] for a in part],dtype=float)
        keys='wave_ms raw slow level target shared pre_gate response_ms'.split()
        print(group,cat,len(part),'medians',np.round([np.median(vec(k)) for k in keys],3),
              'lag',np.round(np.percentile(vec('delay'),[50,100]),3),
              'late',sum(vec('delay')>2),'residue',sum(vec('residual_ms')>0),
              'at onset',sum(vec('gain_at_wave')<.9999),'gate later',sum(vec('gate_shift')>0),
              'target -> air',np.median(vec('shared')-vec('target')),flush=True)


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('base',type=Path)
    cli.add_argument('out',type=Path)
    a=cli.parse_args()
    assert b.digest((a.base/'Engine.h').read_bytes())==FROZEN
    study(a.base,a.out,('main','pairs'))
