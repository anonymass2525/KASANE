"""Offline STORE study. No plug-in, executable or object is built.
python -B tests/store_analysis.py  (requires NumPy and SciPy)
"""
import argparse
import csv
from pathlib import Path
import subprocess
import math
import re
import numpy as np
from scipy.io import wavfile
from scipy.signal import lfilter, butter, sosfilt

ROOT=Path(__file__).resolve().parents[1]
FREQ=(965.*1.065**np.arange(40)-875.).astype("f")
VOWELS={"a":(790,1230,2600),"o":(480,831,2470),"i":(290,2280,3000),
        "u":(354,1320,2380),"e":(510,1890,2540)}

def rms(x):
    return math.sqrt(np.mean(x*x))

def unit(x):
    return x/np.linalg.norm(x)

def colour(frames):
    power=np.sum(frames*frames,axis=0,dtype='f')
    return np.floor(np.sqrt(power/power.max())*65535+.5).astype(int)

def distance(a,b):
    return math.degrees(math.acos(np.clip(unit(a)@unit(b),-1.,1.)))

def voice(t,key,f0,phase=0.,vibrato=0.):
    # Synthetic periodic source with five resonances. All signals are original.
    cycles=f0*t-vibrato*f0*np.cos(2*np.pi*5*t)/(2*np.pi*5)
    x=np.zeros_like(t)
    for k in range(1,min(70,int(8500/f0)+1)):
        f=k*f0
        a=(1+2.3*f/(3000+f))*(1+1.93/(1+(1950/f)**6))/k**.98
        for freq,width in zip((*VOWELS[key],3440,4520),(105,132,197,275,360)):
            a*=math.hypot(1-(f/freq)**2,width*f/freq**2)**(-.89)
        x+=a*np.sin(2*np.pi*k*(cycles+phase)-1.19*np.arctan(k/3.3))
    return x*(.12/rms(x))

def noise(t,rate,rng,lo,hi):
    y=sosfilt(butter(3,[lo,hi],btype="band",fs=rate,output="sos"),rng.standard_normal(len(t)))
    return y*(.12/rms(y))

def smoothstep(t,lo,hi):
    return .5-.5*np.cos(np.pi*np.clip((t-lo)/(hi-lo),0,1))

class Track:
    """Approximate v1.5 front end. Sampling order matches Engine::tick.
    SciPy uses different floating-point rounding from the SSE operations.
    """
    def __init__(self,x,rate,at=0,ms=200):
        hop=int(rate*.001+.5)
        begin=int(math.ceil(at/hop))*hop
        n=min(len(x),begin+round(rate*ms/1000))
        self.pos=np.arange(begin,n,hop)
        self.time=(self.pos-at)*1000/rate
        rows=np.arange(0,n,hop)
        x=np.asarray(x[:n],dtype=np.float64)
        peak=np.maximum.reduceat(abs(x[1:rows[-1]+1]),rows[:-1]) if len(rows)>1 else np.empty(0)
        # At index 0 the engine runs a one-sample control tick.
        signal=np.r_[abs(x[0]),peak]>.00018
        x=x-lfilter([110/rate],[1.,110/rate-1],x)
        env=1./(.004*rate)
        level=np.sqrt(lfilter([env],[1.,env-1],x*x)[rows])
        # Pair of complex one-poles for each of 40 bands.
        raw=np.empty((len(rows),40),dtype="f")
        for j,f in enumerate(FREQ):
            k=np.float32(6.2831853*(78+.052*float(f))/rate)
            g=k/(np.float32(1)+k)
            w=2*np.pi*float(f)/rate
            pole=complex((1-g)*np.float32(math.cos(w)),(1-g)*np.float32(math.sin(w)))
            y=lfilter([g],[1.,-pole],x)
            raw[:,j]=abs(lfilter([g],[1.,-pole],y)[rows])
        live=np.zeros(40,'f')
        for row in raw:
            live+=np.where(row>live,np.float32(.32),np.float32(.115))*(row-live)
            row[:]=live
        power=raw**2
        unvoiced=np.clip(1.42*power[:,FREQ>=3750].sum(1)/(power.sum(1)+1.e-15)-.038,0,1)
        loud=np.clip((level-.00006)*.80,0,.38)*(1-unvoiced)
        top=raw.max(1)
        valid=signal&(loud>.00085)&(unvoiced<.38)&(top>=.001)
        self.ok=valid[begin//hop:]
        self.X=raw[begin//hop:]/np.maximum(top[begin//hop:,None],1.e-15)
        self.stride=int(rate/5000+.5)
        coef=7300/(rate+7300)
        for _ in range(3):
            x=lfilter([coef],[1.,coef-1],x)
        self.wave=np.pad(x[self.stride-1::self.stride],(256,0))
        low,high=int(rate/self.stride/610),int(rate/self.stride/72)
        self.lags=np.arange(low-1,high+2)[:,None]+np.arange(88)
        self.periodicity={}

    def voiced(self,i):
        if i not in self.periodicity:
            self.periodicity[i]=self._voiced(i)
        return self.periodicity[i]

    def _voiced(self,i):
        end=255+(int(self.pos[i])+1)//self.stride
        a=self.wave[end-np.arange(88)]
        b=self.wave[end-self.lags]
        ac=2*(a*b).sum(1)/((a*a+b*b).sum(1)+1.e-9)
        peak=ac.max()
        return bool(peak>=.73 and np.any((ac[1:-1]>.925*peak)&(ac[1:-1]>=ac[:-2])&(ac[1:-1]>ac[2:])))

def old(track):
    n=0
    for frame,(valid,x) in enumerate(zip(track.ok,track.X)):
        n=n+1 if valid else 0
        if n<=16:continue
        if n==17:ref=x
        if (x@ref)**2<.76*(x@x)*(ref@ref):
            n=0
        elif n==80:
            if track.voiced(frame):
                return frame,colour(track.X[frame-63:frame+1])
            n=0
    return None,None

def calibration():
    rate,data=wavfile.read(ROOT/"examples/Aoi-Sora-Voice.wav")
    assert rate==48000
    expected=np.array(list(map(int,re.findall(r"\d+",(ROOT/"src/Vowels.inc").read_text())))).reshape(3,40)
    for k,at in enumerate([16320,43440,74880]):
        track=Track(data/32768.,rate,at)
        j,bands=old(track)
        diff=np.max(abs(bands-expected[k]))
        print("Aoi",k+1,"old commit",track.pos[j],"max code difference",diff,"/ 65535")
        assert track.pos[j]==[20112,47232,78672][k] and diff<=5
        j2,bands2=revised(track)
        assert j2==j and np.array_equal(bands2,bands)
    for at in [17184,44544,76320]:
        track=Track(data/32768.,rate,at)
        a,x=old(track)
        b,y=revised(track)
        assert a==b==79 and np.array_equal(x,y)
    print("Aoi and Revoice demo: 6/6 windows and 240/240 band codes unchanged")


def selection(track):
    n=0
    retry=False
    slices=[]
    for frame,valid in enumerate(track.ok):
        if not valid:
            n=0
            retry=False
            slices.clear()
            continue
        n+=1
        if n<=16 or n%8:continue
        x=track.X[frame-7:frame+1].sum(0)
        if any((x@y)**2<.985*(x@x)*(y@y) for y in slices) or (n%16==0 and not track.voiced(frame)):
            n=0
            retry=True
            slices.clear()
            continue
        slices.append(x)
        if n==80:
            frames=track.X[frame-63:frame+1].copy()
            if retry:
                frames[:16]*=np.arange(1,17,dtype="f")[:,None]/16
            return frame,frames
    return None,None

def revised(track):
    frame,frames=selection(track)
    return frame,None if frame is None else colour(frames)

def trial(x,rate,at):
    # Keep the reference strictly outside the 200 ms decision window.
    z=Track(x,rate,at,ms=280)
    assert z.time[-64]>200
    z.reference=colour(z.X[-64:])
    keep=z.time<200
    z.pos,z.time,z.ok,z.X=(a[keep] for a in (z.pos,z.time,z.ok,z.X))
    return z

def cases():
    # Deterministic development set. The Aoi trials use separate waveforms.
    # Time zero is STORE down. Every candidate gets the same 200 ms deadline.
    for rate in (22050,44100,48000,88200,96000,192000):
        at=round(.05*rate)+11
        t=(np.arange(at+round(.28*rate))-at)/rate
        for index,vowel in enumerate("aiueo"):
            for hz in (121,193,273):
                rng=np.random.default_rng(rate+index*19+hz*1000)
                phase=rng.random()
                target=voice(t,vowel,hz,phase)
                prev=voice(t,"ueoai"[index],hz,phase)
                breath=noise(t,rate,rng,230,2800)
                fade=smoothstep(t,.021+.005*index,.055+.004*index)
                for name,x in (
                    ("steady",target),
                    ("vibrato",voice(t,vowel,hz,phase,.013)+.14*breath),
                    ("mixed",target+.74*breath*(1-fade)),
                    ("transition",prev*(1-fade)+target*fade),
                    ("aspiration",breath*(1-fade)+target*fade)
                ):
                    yield name,vowel,hz,rate,trial(x,rate,at)
        # No sustained voiced target. A bad overwrite counts as an error.
        for name,x in (
            ("silence",np.zeros_like(t)),
            ("hiss",noise(t,rate,rng,4800,8900)),
            ("noise",noise(t,rate,rng,150,2900)),
            ("short",voice(t,"a",160)*(t>=0)*(t<.042)),
        ):
            yield name,"-",0,rate,Track(x[:at+round(.2*rate)],rate,at)

def aoi_trials():
    # Use the singing example as a separate set. To avoid charging the
    # singer's own pitch and timbre motion to noise, compare each capture
    # against the same 64 ticks in a clean copy of that performance.
    rate,pcm=wavfile.read(ROOT/"examples/Aoi-Sora-Voice.wav")
    assert rate==48000
    at=4800
    for k,(vowel,start) in enumerate(zip("aoi",(17184,44544,76320))):
        x=pcm[start-at:start+9600]/32768.
        t=(np.arange(len(x))-at)/rate
        clean=Track(x,rate,at)
        for scale in (.42,.80):
            for end in (48,60,72,84):
                rng=np.random.default_rng(77321+end*7+k)
                n=noise(t,rate,rng,320,3400)*scale*rms(x[at:at+4320])/.12
                gate=smoothstep(t,-.014,-.004)*(1-smoothstep(t,.018,end*.001))
                z=Track(x+n*gate,rate,at)
                rec=dict(case="aoi",vowel=vowel,hz=None,rate=rate,noise=scale,fade_ms=end)
                for version,method in (("old",old),("new",revised)):
                    j,data=method(z)
                    rec[version+"_ms"]=None if j is None else round(float(z.time[j]),4)
                    rec[version+"_deg"]=None if j is None else round(distance(data,colour(clean.X[j-63:j+1])),5)
                yield rec

def check_cpp(track,expected,frames):
    # Execute the actual header's decision and 40 accumulators by constant evaluation.
    # Pass approximate input features only. The SSE and autocorrelation front end is
    # explicitly outside this check. No object, plug-in or executable is generated.
    def floats(row):
        return "{"+",".join(float(x).hex()+"f" for x in row)+"}"
    count=len(track.X)
    data=",\n".join(floats(row) for row in track.X)
    checks=",".join("1" if v else "0" for v in track.ok)
    pitch=",".join("1" if track.voiced(i) else "0" for i in range(count))
    sums=np.zeros(40,dtype="f")
    if expected is not None:
        for row in frames:
            sums+=row*row
    index=-1 if expected is None else expected
    source=f"""
#include "StoreWindow.h"
constexpr float data[][40]={{{data}}};
constexpr int clean[]={{{checks}}};
constexpr int voiced[]={{{pitch}}};
constexpr float expected[]={floats(sums)};
constexpr bool compare(){{
    StoreWindow w;
    for(int i=0;i<{count};++i){{
        if(w.push(clean[i],1.f,data[i],[i]{{return voiced[i]!=0;}})){{
            if(i!={index})return false;
            for(int j=0;j<40;++j)if(w.sum[j]!=expected[j])return false;
            return true;
        }}
    }}
    return {index}==-1;
}}
static_assert(compare());
"""
    subprocess.run(["g++","-std=c++17","-fsyntax-only","-I",str(ROOT/"src"),"-x","c++","-"],
                   input=source,text=True,check=True)

def regression(rows):
    # Numerical regression limits for this fixed corpus, not listening thresholds.
    assert len(rows)==498
    for row in rows:
        if row["case"] in ("silence","hiss","noise","short"):
            assert row["new_ms"] is None, row
        else:
            assert row["new_ms"] is not None and row["new_ms"]<200, row
            assert np.isfinite(row["new_deg"]), row
    for name in ("mixed","transition","aspiration","aoi"):
        errors=[row["new_deg"] for row in rows if row["case"]==name]
        assert len(errors)==(24 if name=="aoi" else 90)
        assert np.percentile(errors,95)<1., name
    print("PASS held vowels, rejection, capture deadlines and spectral error")

def study(args):
    calibration()
    rows=[]
    tested=0
    for name,vowel,hz,rate,z in cases():
        a,x=old(z)
        b,frames=selection(z)
        y=colour(frames) if b is not None else None
        if name in ("steady","vibrato"):
            assert a==b and np.array_equal(x,y), (name,vowel,hz,rate)
        if args.cpp and rate==48000 and ((hz==193 and vowel in "ai") or not hz):
            check_cpp(z,b,frames)
            tested+=1
        # Spectral difference, not perceptual quality or phoneme accuracy.
        target=z.reference if hz else None
        rec=dict(case=name,vowel=vowel,hz=hz,rate=rate,noise=None,fade_ms=None)
        for version,j,data in (("old",a,x),("new",b,y)):
            rec[version+"_ms"]=None if j is None else round(float(z.time[j]),4)
            rec[version+"_deg"]=None if j is None or target is None else round(distance(data,target),5)
        rows.append(rec)
    rows.extend(aoi_trials())
    if args.csv:
        with open(args.csv,"w",encoding="utf-8",newline="") as f:
            out=csv.DictWriter(f,fieldnames=rows[0].keys(),lineterminator="\n")
            out.writeheader()
            out.writerows(rows)
    print("cases",len(rows),"C++ static traces",tested)
    for name in dict.fromkeys(r["case"] for r in rows):
        group=[r for r in rows if r["case"]==name]
        print(name,len(group))
        for v in ["old","new"]:
            def quant(key):
                values=[r[v+key] for r in group if r[v+key] is not None]
                return np.round(np.percentile(values,[50,95,100]),3) if values else "-"
            print(v,sum(r[v+"_ms"] is not None for r in group),"commits; p50, p95, max ms",quant("_ms"),"deg",quant("_deg"))
    print("missed",[(r["case"],r["vowel"],r["hz"],r["rate"]) for r in rows if r["hz"]!=0 and r["new_ms"] is None][:15])
    regression(rows)

if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--csv")
    parser.add_argument("--cpp",action="store_true")
    study(parser.parse_args())
