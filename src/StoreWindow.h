#pragma once
// REVOICE STORE only. One tick is round(rate / 1000) samples, no lookahead.
// A stable first take uses the original normalisation and energy sum in
// frame order. This struct holds no audio.
struct StoreWindow {
    static constexpr int bands=40, settle=16, slice=8, slices=8;
    static constexpr int limit=settle+slice*slices;
    static constexpr float similarity2=.985f;
    float shape[slices][bands]{},norm2[slices]{},sum[bands]{};
    int ticks=0;
    bool retry=false;

    // Each row and accumulator is cleared on first use after a reset.
    constexpr void reset(){ticks=0;retry=false;}
    constexpr void reject(){ticks=0;retry=true;}

    template<class Periodic>
    constexpr bool push(bool clean,float peak,const float* live,Periodic periodic){
        if(!clean||!(peak>=.001f)||ticks>=limit){reset();return false;}
        ++ticks;
        if(ticks<=settle)return false;
        const int t=ticks-settle-1;
        const int row=t/slice;
        // After a failed stability check, suppress the fading tail of the
        // previous sound. The stability check itself sees every frame at
        // full weight. No extra waiting or buffered lookahead is required.
        const float weight=retry&&t<settle?float(t+1)/settle:1.f;
        for(int k=0;k<bands;++k){
            float x=live[k]/peak;
            if(!t)sum[k]=0;
            if(t%slice==0)shape[row][k]=0;
            float weighted=x*weight;
            sum[k]+=weighted*weighted;
            shape[row][k]+=x;
        }
        if((t+1)%slice)return false;

        // Compare all pairs, not just adjacent frames. Slow formant drift
        // can pass an adjacent-frame test throughout an entire transition.
        float power=0;
        for(float x:shape[row])power+=x*x;
        norm2[row]=power;
        for(int prior=0;prior<row;++prior){
            float dot=0;
            for(int k=0;k<bands;++k)dot+=shape[prior][k]*shape[row][k];
            if(dot*dot<similarity2*norm2[prior]*power){reject();return false;}
        }
        // Only request pitch evidence at ticks 32, 48, 64 and 80.
        if(row%2==1&&!periodic()){reject();return false;}
        return ticks==limit;
    }
};
