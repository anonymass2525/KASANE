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

// KSNE v2 reads v1 (14 parameters, Classic sound). Little endian uint32s on x64. The state only stores controls, never microphone data.
constexpr int words=Count+4;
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
inline tresult save(IBStream* s,const double* p){
    uint32_t w[words]{0x454e534bu,2,Count};
    for(int i=0;i<Count;++i) w[i+3]=encode(p[i]);
    w[words-1]=checksum(w);
    return transfer(s,w,true);
}
inline tresult load(IBStream* s,double* p){
    uint32_t w[words]{};
    if(transfer(s,w,false,3)!=kResultOk || w[0]!=0x454e534bu)return kResultFalse;
    const bool legacy=w[1]==1 && w[2]==14;
    if(!legacy && (w[1]!=2 || w[2]!=Count))return kResultFalse;
    const int n=int(w[2]);
    if(transfer(s,w+3,false,n+1)!=kResultOk || checksum(w,n+4)!=w[n+3])return kResultFalse;
    for(int i=0;i<n;++i) if(w[3+i]>10000000u) return kResultFalse;
    for(int i=0;i<n;++i) p[i]=decode(i,w[3+i]);
    for(int i=n;i<Count;++i) p[i]=(i==Silk?0.:spec[i].initial);
    return kResultOk;
}
// UI-thread state publication. A newer state always supersedes an old audio block's edits.
// The render thread uses a single snapshot attempt, never a wait loop.
class Shared {
    std::atomic<uint32_t> epoch{0};
    std::atomic<uint64_t> data[Count]{};
public:
    Shared(){for(int i=0;i<Count;++i)data[i].store(encode(spec[i].initial));}
    void restore(const double* p) {
        uint32_t next=epoch.fetch_add(1)+2;
        for(int i=0;i<Count;++i) data[i].store((uint64_t(next)<<32)|encode(p[i]));
        epoch.store(next);
    }
    void edit(uint32_t rev,int i,double value) {
        auto prev=data[i].load();
        if((prev>>32)==rev)
            data[i].compare_exchange_strong(prev,(uint64_t(rev)<<32)|encode(value));
    }
    bool snapshot(double* dst,uint32_t& rev) const {
        uint32_t n=epoch.load();
        if(n&1)return false;
        double tmp[Count];
        for(int i=0;i<Count;++i) tmp[i]=decode(i,uint32_t(data[i].load()));
        if(n!=epoch.load())return false;
        for(int i=0;i<Count;++i)dst[i]=tmp[i];
        rev=n;
        return true;
    }
    bool updated(uint32_t rev)const{return epoch.load()!=rev;}
};
} // namespace
