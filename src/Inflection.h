#pragma once
// Retain small pitch deviations without transferring the singer's note to the chord.
// A 5 kHz analysis copy, causal autocorrelation, a confidence gate and a moving reference.
// One estimate every six analysis ticks. All offsets are relative to the same write cursor.
struct Inflection {
    float samples[256]{},coef=0,f1=0,f2=0,f3=0;
    int write=0,stride=1,remain=1,minLag=8,maxLag=68,pending=0,warm=0;
    float ref=0,recent=0,filtered=0,offset=0;
    // STORE and Human may ask about the same analysis samples in one tick.
    // Invalidate on a new decimated sample, including after a transport reset.
    float cached=-1;
    void prepare(double rate){
        stride=int(rate/5000+.5);
        double sr=rate/stride;
        coef=float(7300./(rate+7300.));
        minLag=int(sr/610.);maxLag=int(sr/72.);
        reset();
    }
    void reset(){
        for(auto& s:samples)s=0;
        f1=f2=f3=ref=recent=filtered=offset=0;
        pending=write=warm=0;remain=stride;cached=-1;
    }
    void push(float x){
        f1+=coef*(x-f1); f2+=coef*(f1-f2); f3+=coef*(f2-f3);
        if(--remain==0){remain=stride;cached=-1;samples[write]=f3;write=(write+1)&255;}
    }
    float estimate(){
        if(cached<0)cached=measure();
        return cached;
    }
    float measure() const {
        float ac[92]{};
        float peak=0;
        for(int k=minLag-1;k<=maxLag+1;++k){
            float energy=0,cross=0;
            for(int n=0;n<88;++n){
                int i=write+255-n;
                float x=samples[i&255],y=samples[(i-k)&255];
                energy+=x*x+y*y;cross+=x*y;
            }
            ac[k]=2*cross/(energy+1.e-9f);
            if(ac[k]>peak)peak=ac[k];
        }
        if(peak<.73f)return 0;
        for(int k=minLag;k<=maxLag;++k){
            if(ac[k]>.925f*peak&&ac[k]>=ac[k-1]&&ac[k]>ac[k+1]){
                float den=2*ac[k]-ac[k-1]-ac[k+1];
                return k+.5f*clip((ac[k+1]-ac[k-1])/(den+1.e-8f),-1,1);
            }
        }
        return 0;
    }
    void tick(bool voiced) {
        if(++pending==6){
            pending=0;
            float now=voiced?estimate():0;
            if(now==0||recent==0||now>recent*1.033f||now<recent*.968f){
                warm=0;ref=now;filtered=0;
            }else {
                ref+=.091f*(now-ref);
                float residual=ref/now-1.f;
                if(residual>.024f||residual<-.024f){
                    warm=0;ref=now;filtered=0;
                }else{
                    if(warm<12)++warm;
                    filtered=clip(residual,-.012f,.012f)*(warm/12.f);
                }
            }
            recent=now;
        }
        offset+=.115f*(filtered-offset);
    }
};
// Complex resonators grouped in fours, with identical arithmetic to the original scalar bank.
struct Analysis4 {
    __m128 c{},s{},g{},u{},v{},a{},b{};
    void clear(){u=v=a=b=_mm_setzero_ps();}
    void push(__m128 x){
        const __m128 t=_mm_add_ps(_mm_sub_ps(_mm_mul_ps(c,u),_mm_mul_ps(s,v)),_mm_mul_ps(g,x));
        v=_mm_add_ps(_mm_mul_ps(s,u),_mm_mul_ps(c,v));u=t;
        const __m128 q=_mm_add_ps(_mm_sub_ps(_mm_mul_ps(c,a),_mm_mul_ps(s,b)),_mm_mul_ps(g,u));
        b=_mm_add_ps(_mm_add_ps(_mm_mul_ps(s,a),_mm_mul_ps(c,b)),_mm_mul_ps(g,v));a=q;
    }
    void magnitudes(float* to) const{
        _mm_storeu_ps(to,_mm_sqrt_ps(_mm_add_ps(_mm_mul_ps(a,a),_mm_mul_ps(b,b))));
    }
};
