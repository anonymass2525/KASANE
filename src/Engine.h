#pragma once
#include <stdint.h>
#if defined(KASANE_GNU_PE)
// Freestanding build only uses intrinsics, no allocation API in mm_malloc.h.
#define _MM_MALLOC_H_INCLUDED
#endif
#include <xmmintrin.h>

// All storage is part of the instance. The render path has no allocation, I/O or locks.
namespace kasane {
enum Param : int { Memory, LiveFrom, Hold, Body, Breath, Life, Release, Level, Mix,
                   Low, Mid, High, Lead, Bypass, Silk, Ensemble, Focus, Human,
                   Revoice, Morph, Span, Write, Status, Count };
struct Spec { uint32_t id; const char* title; const char* unit; double initial, lo, hi; int steps; };
inline constexpr Spec spec[Count] = {
    {100,"Memory","%",1,0,100,0}, {101,"Live From","MIDI",0.5,0,128,128},
    {102,"Hold","",0,0,1,1}, {103,"Body","%",.46,0,100,0},
    {104,"Breath","%",.52,0,100,0}, {105,"Life","%",.35,0,100,0},
    {106,"Release","ms",.20,20,520,0}, {107,"Output","%",.50,0,200,0},
    {108,"Mix","%",1,0,100,0}, {120,"Key 48 C3","",0,0,1,1},
    {121,"Key 55 G3","",0,0,1,1}, {122,"Key 62 D4","",0,0,1,1},
    {123,"Live 64 E4","",0,0,1,1}, {199,"Bypass","",0,0,1,1},
    {130,"Silk","",1,0,1,1}, {131,"Ensemble","%",.78,0,100,0},
    {132,"Focus","%",.78,0,100,0}, {133,"Human","%",.62,0,100,0},
    {140,"Revoice","",0,0,1,1}, {141,"Morph","%",.5,0,100,0},
    {142,"Vowel Span","%",1,0,100,0}, {143,"Write Slot","",0,0,6,6},
    {144,"Slot Status","",0,0,15,15}
};
inline int indexOf(uint32_t id) {
    for(int i=0;i<Count;++i) if(spec[i].id==id) return i;
    return -1;
}
inline double unit(double x) {return !(x>0.) ? 0.: (x<1.?x:1.);}
inline double canonical(int i,double x){
    int n=spec[i].steps;
    return n ? int(unit(x)*n+.5)/double(n) : unit(x);
}
inline float root(float x) {
#if defined(_MSC_VER)
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
#else
    return __builtin_sqrtf(x);
#endif
}
inline float clip(float v,float lo=0.f,float hi=1.f){return v>lo?(v<hi?v:hi):lo;}
inline float blend(float a,float b,float t){return a+(b-a)*t;}
inline float limit(float x){
    // Unity up to -3 dBFS; soft ceiling only on the processed signal.
    float a=x<0?-x:x;
    if(a<.70f) return x;
    float r=.70f+.29f*(a-.70f)/(.29f+a-.70f);
    return x<0?-r:r;
}
inline double wrap(double x){ return x>=1 ? x-1:x; }
// Range reduced sine in cycles. Setup and synthesis share the same arithmetic.
inline float sine(double phase){
    double x=phase>.75?phase-1:(phase>.25?.5-phase:phase);
    x*=6.283185307179586;
    const double t=x*x;
    return float(x*(1+t*(-1./6+t*(1./120+t*(-1./5040+t*(1./362880+t*(-1./39916800+t/6227020800.)))))));
}
struct Frame { float l,r; };
#include "Silk.h"
#include "Inflection.h"
#include "Revoice.h"
#include "Articulation.h"
#include "Onset.h"
class Engine {
public:
    static constexpr int bands=40, partials=64, poly=8, total=poly+4;
    double p[Count]{};
    RevoiceEngine recall;
    Engine(){ recall.bank.defaults(); for(int k=0;k<Count;++k) p[k]=spec[k].initial; }
    void prepare(double sr){
        rate=sr; hop=int(sr*.001+.5);
        const double r=1.065;
        float co[bands],si[bands],ga[bands];
        double f=965.;
        for(int b=0;b<bands;++b){
            freq[b]=float(f-875.);
            double t=freq[b]/rate;
            float k=float(6.2831853*(78+.052*freq[b])/rate);
            ga[b]=k/(1.f+k);
            co[b]=(1.f-ga[b])*sine(t+.25); si[b]=(1.f-ga[b])*sine(t);
            f*=r;
        }
        for(int i=0;i<bands;i+=4) {
            filter[i/4].c=_mm_loadu_ps(co+i);
            filter[i/4].s=_mm_loadu_ps(si+i);
            filter[i/4].g=_mm_loadu_ps(ga+i);
        }
        pitchFollow.prepare(sr);
        for(int j=0;j<2;++j){
            double t=(j?6950.:3620.)/sr;
            float k=float(6.28318530718*(j?1900.:1340.)/sr);
            auto& q=airBands[j];
            q.g=k/(1.f+k);
            q.c=(1-q.g)*sine(t+.25); q.s=(1-q.g)*sine(t);
        }
        airScale=root(float(sr/48000.));
        changeStep=float(1./(.025*sr));
        double h=8.175798915643707;
        for(int j=0;j<128;++j){hz[j]=float(h);h*=1.05946309435929526;}
        dcK=float(110./rate); envK=float(1./(.004*rate));
        fadeK=float(1./(.0035*rate)); attackK=float(1./(.007*rate));
        hpK=float(21000./(rate+21000.));
        reset();
    }
    void reset(){
        for(auto& a:filter) a.clear();
        for(float& x:live) x=0;
        for(auto& j:airBands)j.clear();
        pitchFollow.reset();
        articulation={};onset={};
        recall.reset(rate,hop,p[Morph],p[Span],p[Revoice],int(6*p[Write]+.5));
        silk=float(p[Silk]);speaking=silkL=silkR=0;whistle=.5f;
        for(auto& v:voice) v.active=false;
        counter=0; until=0; seed=0x4b615361u;
        hopPeak=power=dc=air=highPass=lastNoise=tailL=tailR=0;
        currentMix=p[Bypass]>.5?0.f:float(p[Mix]); gain=float(2*p[Level]);
        for(int i=Low;i<=Lead;++i) if(p[i]>.5) manual(i,true);
    }
    void parameter(int i,double val){
        if(i<0 || i>=Count) return;
        double old=p[i]; p[i]=canonical(i,val);
        if(old==p[i]) return;
        if(i==Write) recall.arm(int(6*p[Write]+.5));
        if(i==Hold && p[i]<.5) for(int n=0;n<poly;++n){
            Voice& v=voice[n]; if(v.active && !v.down && !v.dying) startRelease(v);
        }
        if(i>=Low && i<=Lead) manual(i,p[i]>.5);
    }
    void noteOn(int ch,int key,int id,float vel) {
        if(key<0||key>127||ch<0||ch>15||!(vel>=0&&vel<=1)) return;
        if(vel==0){noteOff(ch,key,id);return;}
        int slot=-1; uint64_t oldest=~uint64_t(0); int rank=4;
        for(int j=0;j<poly;++j) {
            auto& v=voice[j];
            if(v.active && matches(v,ch,key,id)){slot=j;break;}
            int r=!v.active?0:v.dying?1:!v.down?2:3;
            if(r<rank||(r==rank&&v.order<oldest)){oldest=v.order;slot=j;rank=r;}
        }
        start(slot,ch,key,id,vel);
    }
    void noteOff(int ch,int key,int id){
        for(int i=0;i<poly;++i) {
            auto& v=voice[i];
            if(v.active&&v.down&&matches(v,ch,key,id)){
                v.down=false;
                if(p[Hold]<.5) startRelease(v);
            }
        }
    }
    void pressure(int ch,int key,int id,float val) {
        for(int i=0;i<poly;++i) {
            auto& v=voice[i];
            if(v.active&&matches(v,ch,key,id)) v.touch=clip(val);
        }
    }
    void clearMidi(){
        for(int j=0;j<poly;++j) voice[j].active=false;
        silkL=silkR=tailL=tailR=0;
    }
    Frame tick(float inL,float inR) {
        float x=.5f*(clip(inL,-4,4)+clip(inR,-4,4));
        if(x>hopPeak)hopPeak=x;
        if(-x>hopPeak)hopPeak=-x;
        dc+=dcK*(x-dc); x-=dc;
        power+=envK*(x*x-power);
        __m128 input=_mm_set1_ps(x);
        for(auto& f:filter) f.push(input);
        pitchFollow.push(x);
        if(p[Silk]>.5) silk=clip(silk+changeStep); else silk=clip(silk-changeStep);
        if(--until<=0) { until=hop; control(); }
        float sumL=tailL,sumR=tailR,open=0,softL=silkL,softR=silkR;
        tailL*=1.f-4*fadeK; tailR*=1.f-4*fadeK;
        silkL*=1.f-4*fadeK; silkR*=1.f-4*fadeK;
        for(auto& v:voice) if(v.active) {
            if(v.dying) {
                v.amp-=v.offStep;
                if(v.amp<=0){ v.active=false; continue; }
            } else v.amp=clip(v.amp+attackK);
            float strength=v.amp*v.velocity;
            float breath=strength*v.airGain;
            if(breath>open) open=breath;
            v.phase=wrap(v.phase+v.delta);
            if(silk<1) {
                float sn=sine(v.phase), cs=2*sine(wrap(v.phase+.25)),prev=0,signal=0;
                for(int j=0;j<v.count;++j){
                    v.mag[j]+=v.slope[j];
                    signal+=sn*v.mag[j];
                    float t=sn*cs-prev; prev=sn; sn=t;
                }
                v.last=signal*strength;
                sumL+=v.last*v.panL; sumR+=v.last*v.panR;
            }
            if(silk>0) {
                Frame duo=v.tone.play(strength);
                softL+=duo.l;softR+=duo.r;
            }
        }
        // Frication has one centred excitation, independent of the chord size.
        seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
        float noise=float(seed>>8)*(1.f/8388608.f)-1;
        highPass+=hpK*(noise-highPass);
        lastNoise+=.60f*((noise-highPass)-lastNoise);
        float s=lastNoise*air*open*float(p[Breath])*2.85f;
        gain+=fadeK*(float(p[Level]*2)-gain);
        currentMix+=fadeK*((p[Bypass]>.5?0.f:float(p[Mix]))-currentMix);
        if(currentMix<.000001f) currentMix=0;
        if(currentMix>.999999f) currentMix=1;
        float left=limit((sumL+s)*gain),right=limit((sumR+s)*gain);
        if(silk==0)return {left,right};
        for(auto& b:airBands)b.push(noise);
        float coloured=blend(airBands[0].a,airBands[1].a,whistle)*airScale;
        const float silkAir=onset.apply(air);
        float airOut=silkAir*open*float(p[Breath])*(1+float(p[Focus])*.86f)
                    *(lastNoise*1.98f+coloured*3.9f)*articulation.gain();
        Frame smooth{limit((softL+airOut)*gain),limit((softR+airOut)*gain)};
        if(silk==1)return smooth;
        return {blend(left,smooth.l,silk),blend(right,smooth.r,silk)};
    }
    float mix()const{return currentMix;}
private:
    struct Band {
        float c=0,s=0,g=0,u=0,v=0,a=0,b=0;
        void clear(){u=v=a=b=0;}
        void push(float x){
            const float t=c*u-s*v+g*x;
            v=s*u+c*v;u=t;
            const float q=c*a-s*b+g*u;
            b=s*a+c*b+g*v;a=q;
        }
    }airBands[2];
    Analysis4 filter[bands/4];
    Inflection pitchFollow;
    Articulation articulation;
    Onset onset;
    float silk=1,changeStep=0,whistle=.5f,airScale=1,speaking=0,silkL=0,silkR=0;
    struct Voice {
        SilkVoice tone;
        bool active=false,down=false,dying=false,captured=false;
        int key=0,id=0,ch=0,count=0,stable=0;
        uint64_t order=0;
        float airGain=1,amp=0,offStep=0,velocity=0,touch=0,last=0,panL=0,panR=0;
        float mag[partials]{},slope[partials]{},frozen[bands]{},frozenLevel=0;
        double phase=0,delta=0,lfo=0;
    }voice[total];
    double rate=48000;
    float freq[bands]{},live[bands]{},hz[128]{};
    float dcK=0,envK=0,fadeK=0,attackK=0,hpK=0;
    float hopPeak=0,power=0,dc=0,air=0,highPass=0,lastNoise=0,tailL=0,tailR=0,currentMix=1,gain=1;
    uint64_t counter=0;
    uint32_t seed=0;
    int hop=48,until=0;
    static bool matches(const Voice& v,int ch,int key,int id){
        return v.ch==ch && (id>=0?v.id==id:v.key==key);
    }
    void startRelease(Voice& v) {
        v.dying=true; v.down=false;
        v.offStep=v.amp/float(rate*(.020+.5*p[Release]));
    }
    void manual(int i,bool on){
        const int keys[]={48,55,62,64}; int slot=poly+(i-Low);
        if(on) start(slot,16,keys[i-Low],-1,.80f);
        else if(voice[slot].active) startRelease(voice[slot]);
    }
    void start(int slot,int ch,int key,int id,float vel){
        auto& v=voice[slot];
        if(v.active){
            tailL+=v.last*v.panL;tailR+=v.last*v.panR;
            silkL+=v.tone.lastL;silkR+=v.tone.lastR;
        }
        v.active=v.down=true; v.dying=v.captured=false;
        v.amp=v.touch=v.last=v.frozenLevel=0;v.stable=0;v.airGain=1;
        v.key=key;v.ch=ch;v.id=id;v.velocity=vel;v.order=++counter;
        v.phase=0; v.delta=hz[key]/rate; v.lfo=(key%11)/11.;
        float pan=.38f*(float((key*13+3)%17)/8-1);
        v.panL=root(1-pan); v.panR=root(1+pan);
        v.count=0;
        while(v.count<partials && (v.count+1)*hz[key]<rate*.445){
            v.mag[v.count]=v.slope[v.count]=0;++v.count;
        }
        for(float& a:v.frozen) a=0;
        v.tone.begin(key,v.count,freq,hz[key],pan);
    }
    void control(){
        float peak=0,lo=0,hi=0,hiss=0,fastHi=0,raw[bands];
        for(int i=0;i<bands;i+=4)filter[i/4].magnitudes(raw+i);
        for(int i=0;i<bands;++i){
            float a=raw[i];
            live[i]+=(a>live[i]?.32f:.115f)*(a-live[i]);
            float q=live[i];
            if(q>peak) peak=q;
            if(freq[i]<3750)lo+=q*q;
            else {
                hi+=q*q;
                if(silk>0)fastHi+=a*a;
            }
            if(freq[i]>5500)hiss+=q*q;
        }
        bool signalInHop=hopPeak>.00018f;
        hopPeak=0;
        float level=root(power);
        float unvoiced=clip(1.42f*hi/(lo+hi+1.e-15f)-.038f);
        float targetAir=level*clip(1.6f*unvoiced+.012f);
        air+=(targetAir>air?.35f:.16f)*(targetAir-air);
        if(air<1.e-9f) air=0;
        if(silk>0)articulation.observe(fastHi,hi,unvoiced,air,hop);
        else articulation={};
        if(silk>0)onset.observe(fastHi,hi,unvoiced,targetAir,air,hop);
        else onset={};
        if(tailL>-1.e-10f&&tailL<1.e-10f) tailL=0;
        if(tailR>-1.e-10f&&tailR<1.e-10f) tailR=0;
        float loud=clip((level-.00006f)*.80f,0,.38f)*(1-unvoiced);
        if(silkL>-1.e-10f&&silkL<1.e-10f)silkL=0;
        if(silkR>-1.e-10f&&silkR<1.e-10f)silkR=0;
        whistle+=.18f*(clip(1.26f*hiss/(hi+1.e-15f),.12f,.91f)-whistle);
        bool clean=signalInHop && loud>.00085f && unvoiced<.38f && peak>.00025f;
        recall.advance(p[Morph],p[Span],p[Revoice]);
        recall.learn(clean,peak,live,pitchFollow);
        bool hasLead=false;
        for(auto& v:voice) if(v.active && !v.dying &&
           (v.key>=int(p[LiveFrom]*128+.5) || &v==&voice[poly+3] || v.touch>.65f))hasLead=true;
        float presence=hasLead?clip((level-.001f)*24):0;
        speaking+=(presence>speaking?.11f:.0054f)*(presence-speaking);
        if(silk>0)pitchFollow.tick(clean && p[Human]>.0001);
        for(auto& v:voice) if(v.active) {
            // Arm on a note. Do not store silence or an isolated /s/ in a held key.
            if(!v.captured&&!v.dying){
                v.stable=(signalInHop && loud>.00085f && unvoiced<.38f && peak>.00025f)?v.stable+1:0;
                if(v.stable>=24) {
                    for(int i=0;i<bands;++i) v.frozen[i]=live[i];
                    v.frozenLevel=loud;v.captured=true;
                }
            }
            bool follows=v.key>=int(p[LiveFrom]*128+.5) || &v==&voice[poly+3];
            float mem=(v.captured&&!follows)?float(p[Memory])*(1-v.touch):0;
            float energy=blend(loud,v.frozenLevel,mem);
            float recallMix=follows?0.f:recall.amount;
            float scale=float(p[Memory])*(1.f-v.touch);
            float selected[bands];
            if(scale<=0)recallMix=0;
            v.airGain=1.f-recallMix*scale;
            if(recallMix>0){
                recall.spectrum(v.key,selected);
                energy=blend(energy,blend(loud,RevoiceEngine::level,scale),recallMix);
            }
            float body=float(p[Body]),life=float(p[Life]);
            v.lfo=wrap(v.lfo+(.64+.061*(v.key%7))*hop/rate);
            float motion=sine(v.lfo)*life;
            v.delta=hz[v.key]*(1.+.0034*motion)/rate;
            if(v.captured) v.tone.record(live,loud,clean && !v.dying);
            if(silk>0){
                v.tone.update(v.key,hz[v.key],hop,rate,mem,loud,live,body,life,
                    float(p[Ensemble]),float(p[Focus]),speaking,
                    float(p[Human])*pitchFollow.offset,recallMix,scale,selected);
            }
            if(silk>=1)continue;
            float target[partials],powerSum=0; target[0]=0; int idx=0;
            for(int h=0;h<v.count;++h) {
                float f=(h+1)*hz[v.key];
                while(idx<bands-2 && freq[idx+1]<f) ++idx;
                float z=clip((f-freq[idx])/(freq[idx+1]-freq[idx]));
                float a=blend(live[idx],v.frozen[idx],mem);
                float b=blend(live[idx+1],v.frozen[idx+1],mem);
                if(recallMix>0){
                    a=blend(a,blend(live[idx],selected[idx],scale),recallMix);
                    b=blend(b,blend(live[idx+1],selected[idx+1],scale),recallMix);
                }
                float color=blend(a,b,z);
                float tilt=1+(body-.5f)*1.40f*(1-clip(f/1650));
                float mag=color*tilt*clip((10200-f)/1600)*(1.f+motion*.048f*(h%3-1));
                target[h]=mag; powerSum+=mag*mag;
            }
            // Give sparse high notes a fundamental even between formants.
            if(v.count){
                float m=target[0];
                target[0]+= (.055f+.235f*body)*root(powerSum)+.036f*energy;
                powerSum+=target[0]*target[0]-m*m;
            }
            float normalize=.93f*energy/root(powerSum+1.e-14f);
            for(int h=0;h<v.count;++h)
                v.slope[h]=(.40f/hop)*(normalize*target[h]-v.mag[h]);
        }
    }
};
} // namespace kasane
