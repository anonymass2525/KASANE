#pragma once
// Inside namespace kasane. A timbre stores peak-normalised band magnitudes only.
// Use the same 40 frequency centres at every sample rate.
struct VowelBank {
    static constexpr int bands=40, slots=3, packed=slots*bands/2;
    using Row=uint16_t[bands];
    inline static constexpr Row factory[slots]={
#include "Vowels.inc"
    };
    Row value[slots]{};
    void restore(int index){
        for(int j=0;j<bands;++j)value[index][j]=factory[index][j];
    }
    void defaults(){for(int i=0;i<slots;++i)restore(i);}
    unsigned mask() const {
        unsigned m=0;
        for(int i=0;i<slots;++i)for(int j=0;j<bands;++j)
            if(value[i][j]!=factory[i][j]){m|=1u<<i;break;}
        return m;
    }
    uint32_t pack(int k)const{
        const auto& row=value[k/(bands/2)];
        int j=(2*k)%bands;
        return uint32_t(row[j])|(uint32_t(row[j+1])<<16);
    }
    void unpack(int k,uint32_t data){
        auto& row=value[k/(bands/2)];
        int j=(2*k)%bands;
        row[j]=uint16_t(data);row[j+1]=uint16_t(data>>16);
    }
    bool valid()const{
        for(auto& row:value){
            bool peak=false;
            for(auto v:row)if(v==65535)peak=true;
            if(!peak)return false;
        }
        return true;
    }
};

// One rising edge captures one stable voiced window. The processor never
// stores a recording, and a reset or a partial window cannot replace a slot.
struct RevoiceEngine {
    VowelBank bank;
    static constexpr int B=VowelBank::bands;
    static constexpr float level=.118f;
    float power[3][B]{},sum[B]{},reference[B]{};
    float morph=.5f,span=1,amount=0,slew=0,step=0;
    int window=0,command=0;
    unsigned custom=0;
    bool done=false,changed=false;
    void normalise(int slot){
        float total=0;
        for(int i=0;i<B;++i){
            float x=bank.value[slot][i]/65535.f;
            power[slot][i]=x*x;total+=x*x;
        }
        for(float& p:power[slot])p/=total+1.e-20f;
    }
    void reset(double rate,int hop,double pos,double distance,double on,int request){
        slew=float(hop/(.021*rate+hop));
        step=float(hop/(.035*rate));
        morph=float(pos);span=float(distance);amount=float(on);
        if(request!=command)done=false;
        command=request;window=0;
        for(int i=0;i<3;++i)normalise(i);
        custom=bank.mask();
    }
    void arm(int request){
        command=request;window=0;done=false;
        if(command>3){
            int slot=command-4;
            bank.restore(slot);commit(slot);
        }
    }
    void commit(int slot){
        normalise(slot);
        done=changed=true;custom=bank.mask();
    }
    void learn(bool clean,float peak,const float* live,Inflection& pitch){
        if(!command||done)return;
        if(!clean||peak<.001f){window=0;return;}
        ++window;
        if(window<=16)return;
        float projection=0,aa=0,bb=0;
        for(int i=0;i<B;++i){
            float x=live[i]/peak;
            if(window==17){reference[i]=x;sum[i]=0;}
            projection+=x*reference[i];aa+=x*x;bb+=reference[i]*reference[i];
            sum[i]+=x*x;
        }
        if(projection*projection<.76f*aa*bb){window=0;return;}
        if(window<80)return;
        if(pitch.estimate()==0){window=0;return;}
        float top=0;
        for(float v:sum)if(v>top)top=v;
        int slot=command-1;
        for(int j=0;j<B;++j)
            bank.value[slot][j]=uint16_t(.5f+65535.f*clip(root(sum[j]/top)));
        commit(slot);
    }
    void advance(double pos,double distance,double on){
        morph+=slew*(float(pos)-morph);
        span+=slew*(float(distance)-span);
        amount=clip(amount+(on>.5?step:-step));
    }
    // Displace matching quantiles of spectral energy along the analysis grid.
    // Keep a small stationary part so two distant formants retain their identity.
    // At each step at least one of the two cursors advances, at most 79 steps.
    void spectrum(int key,float* dst)const{
        float headroom=morph<.5f?morph:1.f-morph;
        float position=2.f*clip(morph+headroom*span*clip((key-55)/7.f,-1,1));
        int slot=position>=1.f?1:0;
        float t=position-slot;
        auto a=power[slot],b=power[slot+1];
        for(int k=0;k<B;++k)dst[k]=.27f*blend(a[k],b[k],t);
        int i=0,j=0;float l=a[0],r=b[0];
        while(i<B&&j<B){
            float energy=l<r?l:r;
            if(energy>0){
                float place=blend(float(i),float(j),t);
                int bin=int(place);float frac=place-bin;
                dst[bin]+=.73f*energy*(1-frac);
                if(bin+1<B)dst[bin+1]+=.73f*energy*frac;
            }
            l-=energy;r-=energy;
            if(l<=0&&++i<B)l=a[i];
            if(r<=0&&++j<B)r=b[j];
        }
        for(int k=0;k<B;++k)dst[k]=.135f*root(dst[k]);
    }
};
