#pragma once
#include <atomic>
#include <new>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstprocesscontext.h>
#include "Engine.h"

namespace kasane {
using namespace Steinberg;
using namespace Steinberg::Vst;
static_assert(sizeof(void*)==8 && sizeof(TChar)==2 && sizeof(ProcessData)==80);
static_assert(std::atomic<uint64_t>::is_always_lock_free);
inline const TUID processorID = INLINE_UID(0xFB20BEBA,0x05914688,0x9E87E842,0x77582566);
inline const TUID controllerID= INLINE_UID(0xE8BAFF47,0x7A694F9D,0x8CE4C800,0xC13B818E);
inline bool equalID(const char* a,const char* b) {
    if(!a||!b)return false;
    for(int i=0;i<16;++i) if(a[i]!=b[i])return false;
    return true;
}
inline void unicode(TChar* to,const char* from){
    for(int i=0;i<127 && from[i];++i) *to++=static_cast<unsigned char>(from[i]);
    *to=0;
}
inline bool valid(double x){return x>=0 && x<=1;}
struct ScopedAudioFP {
    unsigned original;
    ScopedAudioFP(){
#if defined(_MSC_VER)
        original=_mm_getcsr(); _mm_setcsr(original|0x8040);
#else
        original=__builtin_ia32_stmxcsr(); __builtin_ia32_ldmxcsr(original|0x8040);
#endif
    }
    ~ScopedAudioFP(){
#if defined(_MSC_VER)
        _mm_setcsr(original);
#else
        __builtin_ia32_ldmxcsr(original);
#endif
    }
};
// Bounded independent processor and controller pools. Acquisition only at createInstance.
template<class T> struct Pool {
    struct Cell { std::atomic<unsigned> taken{0}; alignas(T) unsigned char bytes[sizeof(T)]; };
    inline static Cell cells[64]{};
    static T* make(){
        for(auto& cell:cells){
            unsigned zero=0;
            if(cell.taken.compare_exchange_strong(zero,1)){
                T* v=::new(static_cast<void*>(cell.bytes)) T();
                v->reservation=&cell.taken;
                return v;
            }
        }
        return nullptr;
    }
    static void destroy(T* v){
        auto* lock=v->reservation;
        v->~T();
        lock->store(0);
    }
};
#define KASANE_REFS(Class) \
    std::atomic<unsigned>* reservation=nullptr; \
    std::atomic<unsigned> refs{1}; \
    uint32 PLUGIN_API addRef() override {return ++refs;} \
    uint32 PLUGIN_API release() override {unsigned r=--refs;if(!r)Pool<Class>::destroy(this);return r;}

// KSNE v3. The write gate and output status are never armed on recall.
// 22 parameters + 3 x 40 unsigned 16-bit magnitudes. No waveform, no MIDI.
constexpr int savedCount=Status;
constexpr int words=savedCount+VowelBank::packed+4;
inline uint32_t encode(double v){return uint32_t(unit(v)*10000000.+.5);}
inline double decode(int k,uint32_t v){return canonical(k,v/10000000.);}
inline uint32_t checksum(const uint32_t* w,int len=words) {
    uint32_t crc=0xffffffffu;
    for(int i=0;i<len-1;++i) {
        crc^=w[i];
        for(int j=0;j<32;++j) crc=(crc>>1)^((crc&1)?0xEDB88320u:0u);
    }
    return ~crc;
}
inline tresult transfer(IBStream* stream,uint32_t* w,bool writing,int len=words){
    if(!stream)return kInvalidArgument;
    int32 at=0, size=len*4;
    while(at<size){
        auto* buf=reinterpret_cast<unsigned char*>(w)+at;
        int32 done=0;
        tresult r=writing?stream->write(buf,size-at,&done):stream->read(buf,size-at,&done);
        if(r!=kResultOk||done<=0||done>size-at) return kResultFalse;
        at+=done;
    }
    return kResultOk;
}
inline tresult save(IBStream* s,const double* p,const VowelBank& bank){
    uint32_t w[words]{0x454e534bu,3,savedCount};
    for(int i=0;i<savedCount;++i) w[i+3]=i==Write?0:encode(p[i]);
    for(int i=0;i<VowelBank::packed;++i)w[3+savedCount+i]=bank.pack(i);
    w[words-1]=checksum(w);
    return transfer(s,w,true);
}
inline tresult load(IBStream* s,double* p,VowelBank& dest){
    uint32_t w[words]{};
    if(transfer(s,w,false,3)!=kResultOk || w[0]!=0x454e534bu)return kResultFalse;
    if(!((w[1]==1 && w[2]==14)||(w[1]==2 && w[2]==18)||(w[1]==3 && w[2]==savedCount)))
        return kResultFalse;
    const int n=int(w[2]), extras=w[1]==3?VowelBank::packed:0;
    const int size=4+n+extras;
    if(transfer(s,w+3,false,size-3)!=kResultOk || checksum(w,size)!=w[size-1])return kResultFalse;
    for(int i=0;i<n;++i) if(w[3+i]>10000000u) return kResultFalse;
    VowelBank bank;
    if(extras){
        if(w[3+Write]!=0)return kResultFalse;
        for(int i=0;i<extras;++i)bank.unpack(i,w[3+n+i]);
        if(!bank.valid())return kResultFalse;
    }else bank.defaults();
    for(int i=0;i<n;++i)p[i]=decode(i,w[3+i]);
    for(int i=n;i<Count;++i)p[i]=(i==Silk?0.:spec[i].initial);
    p[Status]=bank.mask()/15.;
    dest=bank;
    return kResultOk;
}

// Each packed pair carries the restore epoch of its owner. An in-flight
// audio capture cannot replace data from a newer host restore. A second
// sequence count rejects partial slot updates on the save thread.
class Shared {
    std::atomic<uint32_t> epoch{0}, sequence{0};
    std::atomic<uint64_t> data[Count]{}, colors[VowelBank::packed]{};
    static void update(std::atomic<uint64_t>& dest,uint32_t rev,uint32_t value){
        auto prev=dest.load();
        if((prev>>32)==rev)dest.compare_exchange_strong(prev,(uint64_t(rev)<<32)|value);
    }
public:
    Shared(){
        VowelBank bank;bank.defaults();
        double p[Count];
        for(int i=0;i<Count;++i)p[i]=spec[i].initial;
        restore(p,bank);
    }
    void restore(const double* p,const VowelBank& bank){
        uint32_t next=epoch.fetch_add(1)+2;
        uint64_t tag=uint64_t(next)<<32;
        for(int i=0;i<Count;++i)data[i].store(tag|encode(p[i]));
        for(int i=0;i<VowelBank::packed;++i)colors[i].store(tag|bank.pack(i));
        epoch.store(next);
    }
    void edit(uint32_t rev,int i,double value){
        update(data[i],rev,encode(value));
    }
    void publish(uint32_t rev,const VowelBank& bank){
        sequence.fetch_add(1);
        for(int i=0;i<VowelBank::packed;++i)update(colors[i],rev,bank.pack(i));
        sequence.fetch_add(1);
    }
    bool snapshot(double* dst,uint32_t& rev,VowelBank& bank) const {
        uint32_t n=epoch.load(),seq=sequence.load();
        if((n|seq)&1)return false;
        double tmp[Count];VowelBank local;
        for(int i=0;i<Count;++i)tmp[i]=decode(i,uint32_t(data[i].load()));
        for(int i=0;i<VowelBank::packed;++i)local.unpack(i,uint32_t(colors[i].load()));
        if(n!=epoch.load()||seq!=sequence.load())return false;
        for(int i=0;i<Count;++i)dst[i]=tmp[i];
        rev=n;bank=local;
        return true;
    }
    bool updated(uint32_t rev)const{return epoch.load()!=rev;}
};
} // namespace
