#pragma once
// Included after Engine's elementary math helpers inside namespace kasane.
// The four lanes are a central pitch, left and right singers and a soft central double.
// Every partial is added directly. There are no delay lines or pitch-shifted input copies.
struct SilkVoice {
    static constexpr int N=64, B=40, frames=9;
    struct Colour {
        float spectrum[B];
        float level;
    };
    Colour trace[frames]{};
    float timbre[B]{};
    int points=0,ticks=0;
    bool sealed=false;
    float amp[N]{},ramp[N]{},freq[N]{},frac[N]{};
    int bin[N]{};
    float powerWeight[N]{},formants[N]{},scatter[N]{};
    float widthMove=0,trimMove=0,width=0,trim=1,levelTrim=1,bass=0,sideK=0,totalAge=0,pan=0,swarm=0,lastL=0,lastR=0;
    double slow=0,shimmer=0,path=0;
    __m128 phase{},step{};
    int terms=0;
    void begin(int key,int count,const float* centres,float pitch,float lanePan) {
        points=ticks=0;sealed=false;totalAge=swarm=lastL=lastR=0;
        bass=0;levelTrim=trim=1;trimMove=width=widthMove=0;
        slow=(key*41%67)/67.;shimmer=(key*23%29)/29.;path=0;
        pan=lanePan;
        phase=_mm_set_ps(.212f+float(slow)*.35f,.61f+float(shimmer)*.17f,.13f+float(slow)*.24f,0);
        step=_mm_setzero_ps();
        terms=0;
        for(int h=0;h<N;++h){amp[h]=ramp[h]=0;}
        int k=0;
        for(int h=0;h<count;++h){
            float f=pitch*(h+1);
            if(h && f>=10200)break;
            while(k<B-2&&centres[k+1]<f)++k;
            freq[h]=f;bin[h]=k;frac[h]=clip((f-centres[k])/(centres[k+1]-centres[k]));
            powerWeight[h]=1-clip(f/1700);
            formants[h]=clip((f-910)/1040)*clip((5400-f)/1550);
            // A fixed binary phase sequence spreads energy away from a single sharp peak.
            unsigned u=unsigned(h)&(unsigned(h)>>1); u^=u>>4;u^=u>>2;u^=u>>1;
            scatter[h]=(u&1)?-1.f:1.f; ++terms;
        }
    }
    void record(const float* spectrum,float level,bool clean) {
        if(sealed)return;
        if(!clean){sealed=true;return;}
        if(points){
            float xy=0,xx=0,yy=0;
            for(int i=0;i<B;++i) {
                float a=trace[0].spectrum[i],b=spectrum[i]; xy+=a*b;xx+=a*a;yy+=b*b;
            }
            if(xy*xy<.8464f*xx*yy || level<.49f*trace[0].level || level>1.95f*trace[0].level){
                sealed=true;return;
            }
        }
        if((ticks++%16)!=0)return;
        auto& slot=trace[points++];
        for(int i=0;i<B;++i)slot.spectrum[i]=spectrum[i];
        slot.level=level;
        if(points==frames)sealed=true;
    }
    void update(int key,float pitch,int hop,double rate,float mem,float level,const float* live,
                float body,float life,float colour,float focus,float speaking,float keyMotion,
                float recallMix,float depth,const float* selected) {
        double dt=hop/rate;
        sideK=float(1780./(1780.+rate));
        totalAge+=float(dt);
        slow=wrap(slow+dt*(.29+.013*(key%13)));
        shimmer=wrap(shimmer+dt*(4.32+.107*(key%11)));
        path=wrap(path+dt*(.254+.012*(key%7)));
        float drift=sine(slow),vib=sine(shimmer);
        float spreadMotion=sine(wrap(path+.217));
        float memory=points?mem:0;
        // Scan only the stored colour trajectory. The oscillators never replay audio.
        float scan=clip(.5f-.5f*sine(wrap(path+.25f)))*(points>1?points-1:0);
        int lo=int(scan),hi=lo+1<points?lo+1:lo;
        float w=scan-lo;
        float travel=clip(life*1.38f);
        float envelope=level;
        if(memory>0){
            float a=blend(trace[lo].level,trace[hi].level,w);
            float settled=blend(trace[0].level,a,.48f*travel);
            envelope=blend(level,settled,memory);
            for(int k=0;k<B;++k){
                float b=blend(trace[lo].spectrum[k],trace[hi].spectrum[k],w);
                float shape=blend(trace[0].spectrum[k],b,travel);
                timbre[k]=blend(live[k],shape,memory);
            }
        } else for(int k=0;k<B;++k)timbre[k]=live[k];
        if(recallMix>0){
            memory=blend(memory,depth,recallMix);
            envelope=blend(envelope,blend(level,.118f,depth),recallMix);
            for(int k=0;k<B;++k)
                timbre[k]=blend(timbre[k],blend(live[k],selected[k],depth),recallMix);
        }
        float bloom=clip((totalAge-.025f)*3.7f);
        bloom=bloom*bloom*(3-2*bloom);
        float choir=colour*(.23f+.77f*memory)*(.38f+.62f*bloom);
        swarm+=.047f*(choir-swarm);
        levelTrim=root(1.f/(1.f+.65f*swarm*swarm));
        widthMove=(swarm-width)/hop;trimMove=(levelTrim-trim)/hop;
        float bodyDrift=.00105f*drift+.00058f*vib;
        float following=keyMotion*(1-memory);
        float tune=1.f+life*bodyDrift+following;
        float wid=(.00068f+.0026f*colour)*(.72f+.04f*(key%11));
        float delta=float(pitch/rate)*tune;
        step=_mm_mul_ps(_mm_set1_ps(delta),_mm_set_ps(
            1.f+wid*(.31f+.19f*drift-.09f*vib),
            1.f+wid*(1.03f-.20f*spreadMotion+.17f*vib),
            1.f-wid*(.95f+.17f*drift-.13f*vib),1));
        float field=memory*speaking*focus;
        float round=1.f+.047f*life*(drift+spreadMotion);
        float sum=0;
        float target[N];target[0]=0;
        for(int j=0;j<terms;++j){
            int k=bin[j];
            float t=blend(timbre[k],timbre[k+1],frac[j]);
            // A broad, voiced shoulder under the formants softens gaps between harmonics.
            float shoulder=.5f*(timbre[k?(k-1):0]+timbre[k+2<B?k+2:B-1]);
            t=blend(t,shoulder,.095f+.065f*memory);
            float f=freq[j];
            float warmth=1+(body-.38f)*1.22f*powerWeight[j];
            float presence=1.f+formants[j]*(.27f+.38f*focus*(1-memory)+.085f*drift*life);
            float softness=1.f-.45f*clip((f-3800)/4900);
            float mag=t*warmth*presence*softness*clip((10200-f)/1800);
            // Keep the two lowest harmonics firm, including in sparse input spectra.
            if(j==1)mag+=.043f*body*envelope;
            target[j]=mag;sum+=mag*mag;
        }
        if(terms){
            float orig=target[0];
            target[0]+=(.115f+.29f*body)*root(sum)+.047f*envelope;
            sum+=target[0]*target[0]-orig*orig;
        }
        float contour=(1-.34f*field)*(1-.10f*memory)*(1+.16f*focus*(1-memory));
        float norm=.967f*envelope*round*contour/root(sum+1.e-14f);
        float k=(.42f-.24f*memory)/hop;
        for(int j=0;j<terms;++j){
            float shape=1.f-.51f*field*formants[j];
            float out=norm*shape*target[j]*scatter[j];
            ramp[j]=(out-amp[j])*k;
        }
    }
    // Phase in cycles [0,1); odd polynomial evaluated on [-pi/2,pi/2].
    static __m128 sin4(__m128 n) {
        __m128 z=_mm_sub_ps(_mm_set1_ps(.25f),
                 _mm_andnot_ps(_mm_set1_ps(-0.f),_mm_sub_ps(n,_mm_set1_ps(.25f))));
        z=_mm_max_ps(z,_mm_sub_ps(n,_mm_set1_ps(1.f)));
        z=_mm_mul_ps(z,_mm_set1_ps(6.28318530718f));
        __m128 t=_mm_mul_ps(z,z);
        __m128 p=_mm_set1_ps(1.f/6227020800.f);
        p=_mm_add_ps(_mm_mul_ps(p,t),_mm_set1_ps(-1.f/39916800.f));
        p=_mm_add_ps(_mm_mul_ps(p,t),_mm_set1_ps(1.f/362880.f));
        p=_mm_add_ps(_mm_mul_ps(p,t),_mm_set1_ps(-1.f/5040.f));
        p=_mm_add_ps(_mm_mul_ps(p,t),_mm_set1_ps(1.f/120.f));
        p=_mm_add_ps(_mm_mul_ps(p,t),_mm_set1_ps(-1.f/6.f));
        return _mm_add_ps(z,_mm_mul_ps(_mm_mul_ps(t,p),z));
    }
    static __m128 fold(__m128 n){
        const __m128 one=_mm_set1_ps(1.f);
        return _mm_sub_ps(n,_mm_and_ps(one,_mm_cmpge_ps(n,one)));
    }
    Frame play(float strength){
        phase=fold(_mm_add_ps(phase,step));
        const __m128 sn=sin4(phase);
        const __m128 cs=sin4(fold(_mm_add_ps(phase,_mm_set1_ps(.25f))));
        const __m128 two=_mm_set1_ps(2.f);
        const __m128 c2=_mm_add_ps(cs,cs);
        const __m128 twice2=_mm_sub_ps(_mm_mul_ps(c2,c2),two);
        const __m128 twice4=_mm_sub_ps(_mm_mul_ps(twice2,twice2),two);
        __m128 a=sn,b=_mm_mul_ps(c2,a),c=_mm_sub_ps(_mm_mul_ps(c2,b),a),d=_mm_mul_ps(twice2,b);
        __m128 x=_mm_sub_ps(_mm_setzero_ps(),c),y=_mm_sub_ps(_mm_setzero_ps(),b);
        __m128 z=_mm_sub_ps(_mm_setzero_ps(),a),u=_mm_setzero_ps();
        __m128 sum=_mm_setzero_ps();
        for(int k=0;k<terms;k+=4){
            __m128 m=_mm_add_ps(_mm_loadu_ps(amp+k),_mm_loadu_ps(ramp+k));
            _mm_storeu_ps(amp+k,m);
            __m128 ab=_mm_add_ps(_mm_mul_ps(a,_mm_shuffle_ps(m,m,0x00)),_mm_mul_ps(b,_mm_shuffle_ps(m,m,0x55)));
            __m128 cd=_mm_add_ps(_mm_mul_ps(c,_mm_shuffle_ps(m,m,0xaa)),_mm_mul_ps(d,_mm_shuffle_ps(m,m,0xff)));
            sum=_mm_add_ps(sum,_mm_add_ps(ab,cd));
            auto na=_mm_sub_ps(_mm_mul_ps(a,twice4),x);x=a;a=na;
            auto nb=_mm_sub_ps(_mm_mul_ps(b,twice4),y);y=b;b=nb;
            auto nc=_mm_sub_ps(_mm_mul_ps(c,twice4),z);z=c;c=nc;
            auto nd=_mm_sub_ps(_mm_mul_ps(d,twice4),u);u=d;d=nd;
        }
        float v[4];_mm_storeu_ps(v,sum);
        // Preserve a strong centre in mono. Only the backing harmonies open fully.
        width+=widthMove;trim+=trimMove;
        float k=width;
        float carrier=v[0]+.228f*k*v[3];
        float middle=carrier+.234f*k*(v[1]+v[2]);
        float wide=k*(.529f*(v[1]-v[2])+.46f*pan*v[0]);
        bass+=sideK*(wide-bass);
        float side=wide-bass;
        float scale=strength*trim;
        lastL=scale*(middle+side);lastR=scale*(middle-side);
        return {lastL,lastR};
    }
};
