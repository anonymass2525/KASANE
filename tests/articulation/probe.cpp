// Offline, Linux, no SDK or plugin. Receive a single float32 mono stimulus.
// The runner copies Engine.h into a temporary directory and adds readouts.
// Re-run without probes to verify identical output.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "Engine.h"

struct Event { int32_t at,key,velocity; };
struct Sample {float l,r,air,pre,softL,softR,legacyAir;};
int main(int argc,char**argv){
    using namespace kasane;
    if(argc!=7)return 1;
    const int rate=std::atoi(argv[1]), block=std::atoi(argv[2]);
    const int count=std::atoi(argv[3]), n=std::atoi(argv[4]);
    const int mode=std::atoi(argv[5]),arm=std::atoi(argv[6]);
    if(rate<22050||rate>192000||block<=0||n<1||count<0)return 2;
    std::vector<Event> events(count);
    std::vector<float> in(n);
    std::vector<Sample> out(n);
    if(std::fread(events.data(),sizeof(Event),count,stdin)!=size_t(count)||
       std::fread(in.data(),4,n,stdin)!=size_t(n))return 3;
    Engine e;
    if(mode==1)e.p[Silk]=0;
    if(mode==2)e.p[Breath]=0;
    if(mode==3)e.p[Revoice]=1;
    e.prepare(rate);
    int q=0,saved=-1;
    for(int start=0;start<n;start+=block){
        const int end=std::min(n,start+block);
        if(q<count&&events[q].at<start)return 4;
        const int first=q;
        while(q<count&&events[q].at<end)++q;
        int next=first;
        for(int local=0;local<end-start;++local){
            while(next<q&&events[next].at-start==local){
                auto ev=events[next++];
                if(ev.velocity)e.noteOn(0,ev.key,ev.key,ev.velocity/127.f);
                else e.noteOff(0,ev.key,ev.key);
            }
            const int i=start+local;
            if(i==arm)e.parameter(Write,1./6.);
            auto a=e.tick(in[i],in[i]);
            if(e.recall.done&&saved<0)saved=i;
            out[i].l=a.l;out[i].r=a.r;
#ifdef READOUT
            out[i].air=e.probeAir;out[i].pre=e.probePeak;
            out[i].softL=e.probeL;out[i].softR=e.probeR;
            out[i].legacyAir=e.probeLegacy;
#endif
        }
    }
    if(q!=count)return 5;
    if(std::fwrite(out.data(),sizeof(Sample),n,stdout)!=size_t(n))return 6;
    std::fwrite(&saved,4,1,stdout);
    std::fwrite(e.recall.bank.value,2,120,stdout);
}
